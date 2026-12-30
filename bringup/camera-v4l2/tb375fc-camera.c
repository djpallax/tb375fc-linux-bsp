// SPDX-License-Identifier: GPL-2.0-only
/*
 * TB375FC cameras, one at a time: rear OV13B10 on CSI1 and SENINF 2, front
 * SC820CS on CSI0 and SENINF 0, then mux 0 -> CAMSV0 -> raw frames in memory.
 *
 * Each sensor is a subdevice linked to the only video node, which is what
 * libcamera's simple pipeline and its software ISP work with.
 *
 * The writes go through the MDP IOMMU even with MMU_EN clear in the LARB port.
 * The buffers are physically contiguous and mapped there at an IOVA equal to
 * their physical address: both routes then end in the buffer. The page table
 * is the one of the video decoder.
 */
#include <linux/bitfield.h>
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/firmware.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/iommu.h>
#include <linux/iopoll.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/nvmem-consumer.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/pinctrl/consumer.h>
#include <linux/platform_device.h>
#include <linux/pm_domain.h>
#include <linux/pm_runtime.h>
#include <linux/regmap.h>
#include <linux/regulator/consumer.h>
#include <linux/suspend.h>
#include <media/media-device.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-device.h>
#include <media/v4l2-event.h>
#include <media/v4l2-fwnode.h>
#include <media/v4l2-ioctl.h>
#include <media/v4l2-mc.h>
#include <media/v4l2-subdev.h>
#include <media/videobuf2-dma-contig.h>
#include <media/videobuf2-v4l2.h>

#include "capture-data.h"

#define DT_RAW10	0x2b

/* The gate of the "cam" clock mux, and the votes that keep it open */
#define TOP_CLK_CFG_21	0x160
#define HWV_CAM_SET	0xd0
#define HWV_CAM_CLR	0xd4
#define HWV_CAM_DONE	0x1c68
#define CAM_MUX_PDN	BIT(7)

/* The slot Android uses, and log2 of the 8 pixels per clock it takes */
#define TAG		2
#define PIX_MODE	3

/* SENINF, relative to its base. CSI port n is interface 2 * n */
#define SENINF_TOP_CTRL2	0x04
#define SENINF_TOP_MUX_CTRL_0	0x10
#define SENINF_CTRL(i)		(0x200 + 0x1000 * (i))
#define SENINF_CSI2_CTRL(i)	(SENINF_CTRL(i) + 0x10)
#define SENINF_CSI2_S(i, n)	(0xa00 + 0x1000 * (i) + 0x20 + 4 * (n))
#define SENINF_CSI2_CH(i, n)	(0xa00 + 0x1000 * (i) + 0x60 + 4 * (n))
#define SENINF_MUX		0xd00	/* mux 0 */
#define MUX_CTRL_0		(SENINF_MUX + 0x0)
#define MUX_CTRL_1		(SENINF_MUX + 0x4)
#define MUX_OPT			(SENINF_MUX + 0x8)
#define MUX_VC_SEL0		(SENINF_MUX + 0x100)
#define MUX_SRC_MIPI		8
#define CAM_MUX_NUM		43
#define CAM_MUX(n)		(0x17000 + 0x40 * (n))
#define PCSR_CTRL		0x00
#define PCSR_EN			BIT(7)
#define PCSR_OPT		0x04
#define PCSR_IRQ_STATUS		0x0c
#define PCSR_CHK_CTL		0x14
#define PCSR_CHK_RES		0x18
#define PCSR_TAG_VC_SEL		0x20
#define PCSR_TAG_DT_SEL		0x24
#define GCSR_DYN_CTRL		0x17f04
#define GCSR_PAGE_SEL		BIT(7)

/* SMI LARB14: port 0 is the command queue, 1 and 2 are the image writers */
#define LARB_OSTDL(port)	(0x200 + 4 * (port))
#define LARB_NONSEC_CON(port)	(0x380 + 4 * (port))
#define LARB_MMU_EN		BIT(0)

/* CAMSV central */
#define SV_DMA_EN_IMG		0x040
#define SV_DCM_DIS		0x07c
#define SV_SEN_MODE		0x140
#define SV_CMOS_EN		BIT(0)
#define SV_TG_MODE_OFF		BIT(11)
#define SV_VF_CON		0x148
#define SV_VFDATA_EN		BIT(0)
#define SV_PATH_CFG		0x14c
#define SV_DB_LOAD_DIS		BIT(8)
#define SV_ERR_CTL		0x170
#define SV_GRAB_ERR_EN		BIT(5)
#define SV_FRMSIZE_ST		0x188
#define SV_TIME_STAMP_CTL	0x18c
#define SV_MODULE_DB		0x1b4
#define SV_DB_LOAD_FORCE	BIT(26)
#define SV_DB_EN		BIT(30)
#define SV_GROUP_TAG(n)		(0x1b8 + 4 * (n))
#define SV_LAST_TAG		0x1c8
#define SV_FIRST_TAG		0x1cc
#define SV_SW_CTL		0x1d0
#define SV_DCIF_SET		0x1d4
#define SV_DCIF_SEL		0x1d8
#define SV_DONE_EN		0x344
#define SV_DONE			0x348
#define SV_ERR_EN		0x34c
#define SV_ERR			0x350
#define SV_SOF_EN		0x35c
#define SV_SOF			0x360
#define SV_FBC0(t)		(0x540 + 0x40 * (t))
#define SV_FBC_RCNT_INC		BIT(7)
#define SV_FBC_EN		BIT(15)
#define SV_FBC1(t)		(0x544 + 0x40 * (t))
#define SV_FBC_WCNT		GENMASK(15, 8)
#define SV_GRAB_PXL(t)		(0x548 + 0x40 * (t))
#define SV_GRAB_LIN(t)		(0x54c + 0x40 * (t))
#define SV_VF_ST(t)		(0x550 + 0x40 * (t))
#define SV_FORMAT(t)		(0x554 + 0x40 * (t))
#define SV_FORMAT_RAW10		1
#define SV_FORMAT_8BIT		BIT(4)	/* keeps the upper 8 of the 10 bits */
#define SV_FORMAT_USED		(GENMASK(4, 0) | BIT(26))
#define SV_TAGS			8

/* CAMSV write DMA */
#define DMA_CON1_IMG		0x00
#define DMA_CON2_IMG		0x04
#define DMA_CON3_IMG		0x08
#define DMA_CON4_IMG		0x0c
#define DMA_SW_RST_CTL		0x20
#define DMA_CON1_IMG2		0xe0
#define DMA_CON2_IMG2		0xe4
#define DMA_CON3_IMG2		0xe8
#define DMA_CON4_IMG2		0xec
#define DMA_ADDR(t)		(0x200 + 0x40 * (t))
#define DMA_ADDR_MSB(t)		(0x204 + 0x40 * (t))
#define DMA_BASIC(t)		(0x210 + 0x40 * (t))
#define DMA_STRIDE		GENMASK(31, 16)

#define CQ_SW_RST_CTL		0x10

/* Receiver, relative to its CSI port */
#define CSIRX_PORT(n)		(0x8000 * (n))
#define CSIRX_TOP_CTRL		0x4000
#define CSIRX_TOP_SW_RESET	BIT(0)
#define CSIRX_8PIX_SHARE	BIT(16)
#define CSIRX_BG_CORE		BIT(0)
#define CSIRX_BG_LPF		BIT(1)
#define CSIRX_CAL_EN		GENMASK(21, 16)

/* Common to both sensors */
#define SENSOR_ADDR		0x36
#define SENSOR_MODE_SELECT	0x0100
#define SENSOR_SW_RESET		0x0103
#define SENSOR_CODE		MEDIA_BUS_FMT_SBGGR10_1X10
#define SENSOR_FPS		30
#define GAIN_1X			128

/* GT9772B, on the bus of the rear sensor */
#define LENS_ADDR		0x0c
#define LENS_POSITION		0x03
#define LENS_MAX		1023
#define LENS_REST		512	/* no current: where it is without power */
#define LENS_STOP		430	/* from here up it sits on its stop, at infinity */
#define LENS_SPEED		10	/* per millisecond */
#define LENS_MODE		0xed
#define LENS_MODE_ADVANCED	0xab

#define REAR	0
#define FRONT	1

struct cam;
static int ov13b10_set_gain(struct cam *cam, u32 gain);
static int sc820cs_set_gain(struct cam *cam, u32 gain);

static bool full_size;
module_param(full_size, bool, 0444);
MODULE_PARM_DESC(full_size, "Offer the full size too: slow in apps, which take the largest");

struct reg { u16 addr; u8 val; };

struct mode {
	u32 width, height;
	const struct reg *regs;		/* on top of the full-size table */
	unsigned int num_regs;
};

struct sensor {
	const char *name, *table;
	unsigned int port;		/* CSI */
	struct mode modes[2];		/* half the size, then the full one */
	u32 line, lines;		/* pixels per line and lines per frame */
	u16 id_reg, size_reg, exposure_reg;
	u8 id_len, exposure_shift;
	int (*set_gain)(struct cam *cam, u32 gain);
	u32 gain_max;
	u32 id;
};

/*
 * From the mainline ov13b10 driver, at the frame length of the full size, and
 * one row up (0x3813), like the vendor: the first pixel is then blue in both.
 */
static const struct reg ov13b10_half[] = {
	{ 0x3662, 0x88 }, { 0x3714, 0x28 }, { 0x3739, 0x10 }, { 0x37c2, 0x14 },
	{ 0x37d9, 0x06 }, { 0x37e2, 0x0c }, { 0x3808, 0x08 }, { 0x3809, 0x38 },
	{ 0x380a, 0x06 }, { 0x380b, 0x18 }, { 0x3811, 0x07 }, { 0x3813, 0x04 },
	{ 0x3814, 0x03 }, { 0x3816, 0x03 }, { 0x3820, 0x8b }, { 0x3c8c, 0x18 },
	{ 0x4008, 0x00 }, { 0x4009, 0x05 }, { 0x4050, 0x00 }, { 0x4051, 0x05 },
	{ 0x4501, 0x08 }, { 0x5000, 0xfd }, { 0x5001, 0x0d },
};

/* From the vendor's preview table */
static const struct reg sc820cs_half[] = {
	{ 0x3208, 0x06 }, { 0x3209, 0x60 }, { 0x320a, 0x04 }, { 0x320b, 0xc8 },
	{ 0x3213, 0x04 }, { 0x3215, 0x31 }, { 0x3220, 0x01 }, { 0x5000, 0x4e },
	{ 0x5900, 0xf1 }, { 0x5901, 0x04 },
};

static const struct sensor sensors[] = {
	{
		.name = "ov13b10", .table = "lenovo/tb375fc/ov13b10-video.bin",
		.port = 1, .line = 4704, .lines = 3196,
		.modes = {
			{ 2104, 1560, ov13b10_half, ARRAY_SIZE(ov13b10_half) },
			{ 4208, 3120 },
		},
		.id_reg = 0x300a, .id_len = 3, .id = 0x560d42, .size_reg = 0x3808,
		.exposure_reg = 0x3500, .set_gain = ov13b10_set_gain,
		.gain_max = GAIN_1X * 31 / 2,
	}, {
		.name = "sc820cs", .table = "lenovo/tb375fc/sc820cs-video.bin",
		.port = 0, .line = 3520, .lines = 2500,
		.modes = {
			{ 1632, 1224, sc820cs_half, ARRAY_SIZE(sc820cs_half) },
			{ 3264, 2448 },
		},
		.id_reg = 0x3107, .id_len = 2, .id = 0xd154, .size_reg = 0x3208,
		/* in half lines, from bit 4 */
		.exposure_reg = 0x3e00, .exposure_shift = 5,
		.set_gain = sc820cs_set_gain, .gain_max = GAIN_1X * 16,
	},
};

/*
 * One sensor, as a subdevice with a video node of its own. The hardware has a
 * single path to memory, but a node shared by both needs its link switched,
 * and a program does not notice when another one has switched it.
 */
struct camera {
	struct cam *cam;
	struct i2c_client *client;
	struct v4l2_subdev sd;
	struct media_pad pad;
	struct v4l2_ctrl_handler hdl;
	struct v4l2_ctrl *hblank, *vblank;
	const struct mode *mode;
	bool powered;			/* under the lock of hdl */

	struct video_device vdev;
	struct media_pad vpad;
	struct vb2_queue vbq;
	struct v4l2_pix_format fmt;
	struct list_head queued;	/* under slock */
	bool streaming;			/* also while another one is in use */
	u32 sequence;			/* where it was when it was paused */
};

struct frame {
	struct vb2_v4l2_buffer vb;
	struct list_head list;
	dma_addr_t mapped;
};

enum af_state { AF_SETTLE, AF_CLIMB, AF_SCAN, AF_HOLD };

#define AF_ZONES	48

struct af_stats {
	u64 contrast;
	u32 light;
	u16 grid[AF_ZONES];		/* share of the light, 4096 on average */
};

struct cam {
	struct device *dev;
	void __iomem *ana, *seninf, *larb, *sv, *dma, *cq, *sv_in, *dma_in;
	const struct sensor *s;		/* the one in use, and its number */
	const struct mode *mode;
	unsigned int n;
	void __iomem *csi;		/* its port in ana */
	struct clk_bulk_data *clks;	/* first the master clocks of the sensors */
	int num_clks;
	struct dev_pm_domain_list *pds;
	struct i2c_adapter *i2c[2];
	struct gpio_desc *reset[2], *analog, *core[2];
	struct regulator *dovdd, *afvdd;
	struct pinctrl *pins;
	struct pinctrl_state *mclk_on[2], *mclk_off[2];
	u32 trim[2];			/* termination, from the eFuses */
	int irq[3];
	struct regmap *hwv, *topckgen;
	struct mutex vote_lock;
	unsigned int votes;		/* users of the "cam" clock mux */
	struct notifier_block pm_nb;
	bool slept;			/* a vote is held for the resume */
	struct device *path[3];		/* the way to memory, see path_nodes */
	struct device *codec;		/* a user of the IOMMU's page table */
	bool stuck;			/* left powered with writes pending */

	struct media_device mdev;
	struct v4l2_device v4l2;
	struct v4l2_pix_format fmt;	/* of the camera in use */
	struct mutex lock;		/* the video nodes and their queues */
	struct camera cameras[2];
	struct camera *active;		/* the one in use, under lock */
	struct work_struct start_work;
	int start_ret;			/* of that work, once flushed */

	spinlock_t slock;		/* what follows, shared with the interrupt */
	struct list_head *queued;	/* of the camera in use */
	struct frame *cur, *next;	/* being written, and programmed after it */
	u32 sequence, dropped, misses, errors;

	struct work_struct af_work;
	struct frame *af_frame;
	bool af_auto, af_restart, af_turned, af_scanned, af_held;
	enum af_state af;
	int lens, lens_travel;
	int af_last;			/* where it was in focus, also between uses */
	int af_origin, af_best, af_dir, af_wait, af_count, af_quiet;
	u64 af_peak, af_low, af_before, af_after;
	u32 af_light;
	unsigned int af_runs, af_scans;
	struct af_stats af_stats[3];	/* this frame, the one before, in focus */
};

static void rmw(void __iomem *reg, u32 mask, u32 val)
{
	writel((readl(reg) & ~mask) | val, reg);
}

/* ---- sensor ---- */

static int sensor_write(struct cam *cam, u16 reg, u8 val)
{
	u8 buf[] = { reg >> 8, reg, val };
	struct i2c_msg msg = { .addr = SENSOR_ADDR, .len = sizeof(buf), .buf = buf };
	int ret = i2c_transfer(cam->i2c[cam->n], &msg, 1);

	return ret == 1 ? 0 : ret < 0 ? ret : -EIO;
}

static int sensor_read(struct cam *cam, u16 reg, unsigned int len, u32 *val)
{
	u8 idx[] = { reg >> 8, reg }, buf[4];
	struct i2c_msg msg[] = {
		{ .addr = SENSOR_ADDR, .len = sizeof(idx), .buf = idx },
		{ .addr = SENSOR_ADDR, .flags = I2C_M_RD, .len = len, .buf = buf },
	};
	int ret = i2c_transfer(cam->i2c[cam->n], msg, ARRAY_SIZE(msg));

	if (ret != ARRAY_SIZE(msg))
		return ret < 0 ? ret : -EIO;
	for (*val = 0, ret = 0; ret < len; ret++)
		*val = *val << 8 | buf[ret];
	return 0;
}

static int ov13b10_set_gain(struct cam *cam, u32 gain)
{
	return sensor_write(cam, 0x3508, gain >> 7) ?:
	       sensor_write(cam, 0x3509, gain << 1);
}

/* Doubling steps, and the rest in 1/128 */
static int sc820cs_set_gain(struct cam *cam, u32 gain)
{
	static const u8 code[] = { 0x00, 0x08, 0x09, 0x0b, 0x0f };
	unsigned int step = min(fls(gain >> 7) - 1, 4);

	return sensor_write(cam, 0x3e08, code[step]) ?:
	       sensor_write(cam, 0x3e07, min(gain >> step, 0xffU));
}

static void sensor_off(struct cam *cam)
{
	gpiod_set_value_cansleep(cam->reset[cam->n], 1);
	if (cam->n == REAR)
		regulator_disable(cam->afvdd);
	gpiod_set_value_cansleep(cam->core[cam->n], 0);
	gpiod_set_value_cansleep(cam->analog, 0);
	regulator_disable(cam->dovdd);
	pinctrl_select_state(cam->pins, cam->mclk_off[cam->n]);
	clk_disable_unprepare(cam->clks[cam->n].clk);
}

static int sensor_on(struct cam *cam)
{
	int ret;

	ret = clk_prepare_enable(cam->clks[cam->n].clk);
	if (ret)
		return ret;
	ret = pinctrl_select_state(cam->pins, cam->mclk_on[cam->n]);
	if (ret)
		goto clock;
	usleep_range(1000, 2000);
	ret = regulator_enable(cam->dovdd);
	if (ret)
		goto pin;
	/* The vendor's order: the front sensor takes its core supply first */
	if (cam->n == FRONT) {
		usleep_range(5000, 6000);
		gpiod_set_value_cansleep(cam->core[FRONT], 1);
		usleep_range(9000, 10000);
		gpiod_set_value_cansleep(cam->analog, 1);
		usleep_range(5000, 6000);
	} else {
		usleep_range(1000, 2000);
		gpiod_set_value_cansleep(cam->analog, 1);
		usleep_range(1000, 2000);
		gpiod_set_value_cansleep(cam->core[REAR], 1);
		usleep_range(5000, 6000);
		ret = regulator_enable(cam->afvdd);
		if (ret)
			goto rails;
		usleep_range(3000, 4000);
	}
	gpiod_set_value_cansleep(cam->reset[cam->n], 0);
	usleep_range(5000, 6000);
	return 0;

rails:
	gpiod_set_value_cansleep(cam->core[cam->n], 0);
	gpiod_set_value_cansleep(cam->analog, 0);
	regulator_disable(cam->dovdd);
pin:
	pinctrl_select_state(cam->pins, cam->mclk_off[cam->n]);
clock:
	clk_disable_unprepare(cam->clks[cam->n].clk);
	return ret;
}

static int sensor_setup(struct cam *cam)
{
	const struct sensor *s = cam->s;
	const struct firmware *fw;
	u32 id, size;
	size_t i;
	int ret;

	ret = sensor_read(cam, s->id_reg, s->id_len, &id);
	if (ret || id != s->id)
		return dev_err_probe(cam->dev, ret ?: -ENODEV, "sensor ID %#x\n", id);

	ret = request_firmware(&fw, s->table, cam->dev);
	if (ret)
		return ret;
	if (!fw->size || fw->size % 3 || fw->size > SZ_4K)
		ret = -EINVAL;
	for (i = 0; !ret && i < fw->size; i += 3) {
		u16 reg = fw->data[i] << 8 | fw->data[i + 1];

		ret = reg == SENSOR_MODE_SELECT ? -EINVAL :
					      sensor_write(cam, reg, fw->data[i + 2]);
		if (reg == SENSOR_SW_RESET)
			usleep_range(5000, 6000);
	}
	release_firmware(fw);
	for (i = 0; !ret && i < cam->mode->num_regs; i++)
		ret = sensor_write(cam, cam->mode->regs[i].addr, cam->mode->regs[i].val);
	if (ret)
		return ret;

	ret = sensor_read(cam, s->size_reg, 4, &size);
	if (ret)
		return ret;
	if (size != (cam->mode->width << 16 | cam->mode->height))
		return dev_err_probe(cam->dev, -EINVAL, "sensor size %#x\n", size);
	return 0;
}

/* ---- lens: contrast autofocus on the raw frames ---- */

static int lens_reg(struct cam *cam, u8 *buf, int len)
{
	struct i2c_msg msg = { .addr = LENS_ADDR, .len = len, .buf = buf };
	int ret = i2c_transfer(cam->i2c[REAR], &msg, 1);

	return ret == 1 ? 0 : ret < 0 ? ret : -EIO;
}

static void lens_init(struct cam *cam)
{
	u8 buf[] = { LENS_MODE, LENS_MODE_ADVANCED };

	if (lens_reg(cam, buf, sizeof(buf)))
		dev_warn(cam->dev, "lens does not answer\n");
	cam->lens = LENS_REST;
	cam->lens_travel = 0;
}

/*
 * Speeds up and brakes: a lens that starts or stops at once can be heard. It
 * has to leave its stop and land there slower still. 0 is the far end: cutting
 * the power there lets the spring throw it back.
 */
static void lens_move(struct cam *cam, int position)
{
	int speed = 0;

	position = clamp(position, 0, LENS_MAX);
	while (cam->lens != position) {
		int left = abs(position - cam->lens), next;

		speed = min(speed + 2, clamp((LENS_STOP - cam->lens) / 10, 2, LENS_SPEED));
		while (speed > 2 && speed * (speed + 2) / 4 > left)
			speed -= 2;
		speed = min(speed, left);
		next = cam->lens + (position > cam->lens ? speed : -speed);
		if (lens_reg(cam, (u8 []){ LENS_POSITION, next >> 8, next }, 3)) {
			dev_warn_ratelimited(cam->dev, "lens does not answer\n");
			return;
		}
		cam->lens = next;
		cam->lens_travel += speed;
		usleep_range(1000, 1200);
	}
}

#define BLACK		16	/* of a pixel, in the 8 bits that are kept */
#define AF_DEFAULT	350
#define AF_FIRST	100
#define AF_LAST		440
#define AF_STEP		40
#define AF_SCAN_STEP	30

/*
 * Neither the contrast of the middle of the frame nor the shares of the
 * zones depend on the exposure, which has a control loop of its own.
 */
static void af_measure(struct cam *cam, const u8 *frame, struct af_stats *st)
{
	static u8 line[4224];		/* only the work item gets here */
	u32 width = cam->mode->width, height = cam->mode->height;
	u32 zone[AF_ZONES] = {}, x, y, n = 0, rows = 72;
	u64 edges = 0, sum = 0, total = 0;

	for (y = 0; y < rows; y++) {
		u32 row = (height / 4 + y * (height / 2 / rows)) & ~1;
		u32 x0 = (width / 2 - 512) & ~1;

		memcpy(line, frame + row * cam->fmt.bytesperline + x0, 1024);
		for (x = 0; x + 15 < 1024; x += 4) {
			int a = line[x] + line[x + 2] + line[x + 4] + line[x + 6];
			int b = line[x + 8] + line[x + 10] + line[x + 12] + line[x + 14];

			edges += (a - b) * (a - b);
			sum += max(a - 4 * BLACK, 0);
			n++;
		}
	}
	sum = max_t(u64, sum, n * 8);
	st->contrast = mul_u64_u64_div_u64(edges * n, 1 << 20, sum * sum);

	for (y = 0; y < 48; y++) {
		memcpy(line, frame + ((height * y / 48) & ~1) * cam->fmt.bytesperline, width);
		for (x = 0; x < width; x += 16)
			zone[y / 8 * 8 + x * 8 / width] += max(line[x] - BLACK, 0) + 1;
	}
	for (x = 0; x < AF_ZONES; x++)
		total += zone[x];
	for (x = 0; x < AF_ZONES; x++)
		st->grid[x] = min_t(u64, div64_u64((u64)zone[x] * 4096 * AF_ZONES, total),
				    U16_MAX);
	st->light = total;
}

/* How different two frames are, out of 4096 */
static u32 af_difference(const struct af_stats *a, const struct af_stats *b)
{
	u32 i, sum = 0;

	for (i = 0; i < AF_ZONES; i++)
		sum += abs(a->grid[i] - b->grid[i]);
	return sum / AF_ZONES;
}

static void af_enter(struct cam *cam, enum af_state state)
{
	cam->af = state;
	cam->af_count = 0;
	cam->af_quiet = 0;
}

static void af_go(struct cam *cam, int position)
{
	lens_move(cam, position);
	cam->af_wait = 1;	/* this frame was exposed while the lens moved */
}

static void af_hold(struct cam *cam, int position)
{
	dev_dbg(cam->dev, "af: focused at %d, contrast %llu\n", position, cam->af_peak);
	af_go(cam, position);
	cam->af_last = cam->lens;
	cam->af_wait = 3;
	af_enter(cam, AF_HOLD);
	cam->af_runs++;
}

static void af_climb(struct cam *cam, u64 now)
{
	cam->af_origin = cam->lens;
	cam->af_best = cam->lens;
	cam->af_peak = now;
	cam->af_low = now;
	cam->af_before = 0;
	cam->af_after = 0;
	cam->af_turned = false;
	cam->af_dir = cam->lens > AF_LAST - AF_STEP ? -AF_STEP : AF_STEP;
	af_enter(cam, AF_CLIMB);
	af_go(cam, cam->lens + cam->af_dir);
}

/* The top of the parabola through the best point and its neighbours */
static int af_top(struct cam *cam)
{
	s64 l = cam->af_before, c = cam->af_peak, r = cam->af_after;

	if (!l || !r || 2 * c - l - r <= 0)
		return cam->af_best;
	return cam->af_best + clamp((int)div64_s64(cam->af_dir * (r - l),
						   2 * (2 * c - l - r)),
				    -AF_STEP / 2, AF_STEP / 2);
}

static void af_climb_step(struct cam *cam, u64 now)
{
	int next = cam->lens + cam->af_dir;
	bool end = next < 0 || next > AF_LAST;

	cam->af_low = min(cam->af_low, now);
	if (now > cam->af_peak + cam->af_peak / 32) {
		cam->af_before = cam->af_peak;
		cam->af_after = 0;
		cam->af_peak = now;
		cam->af_best = cam->lens;
		cam->af_count = 0;
	} else {
		if (!cam->af_count++)
			cam->af_after = now;
		/* Down on this side, or nothing better in two steps */
		end |= now < cam->af_peak - cam->af_peak / 8 || cam->af_count > 1;
	}
	if (!end) {
		af_go(cam, next);
		return;
	}
	if (cam->af_best == cam->af_origin && !cam->af_turned) {
		cam->af_turned = true;
		cam->af_dir = -cam->af_dir;
		cam->af_before = cam->af_after;
		cam->af_after = 0;
		cam->af_count = 0;
		af_go(cam, cam->af_origin + cam->af_dir);
		return;
	}
	if (!cam->af_scanned && cam->af_low > cam->af_peak - cam->af_peak / 5) {
		/* Flat all the way: too far from focus to know where to go */
		cam->af_scanned = true;
		cam->af_scans++;
		cam->af_dir = cam->lens < (AF_FIRST + AF_LAST) / 2 ? AF_SCAN_STEP : -AF_SCAN_STEP;
		cam->af_peak = 0;
		cam->af_low = U64_MAX;
		af_enter(cam, AF_SCAN);
		af_go(cam, cam->af_dir > 0 ? AF_FIRST : AF_LAST);
		return;
	}
	af_hold(cam, af_top(cam));
}

static void af_scan_step(struct cam *cam, u64 now)
{
	int next = cam->lens + cam->af_dir;

	cam->af_low = min(cam->af_low, now);
	if (now > cam->af_peak) {
		cam->af_peak = now;
		cam->af_best = cam->lens;
	}
	/* Well past a clear peak there is nothing else to look for */
	if (next >= AF_FIRST && next <= AF_LAST &&
	    !(cam->af_peak > 2 * cam->af_low && now < cam->af_peak / 2)) {
		af_go(cam, next);
	} else if (cam->af_peak > cam->af_low + cam->af_low / 4) {
		af_go(cam, cam->af_best);
		af_enter(cam, AF_SETTLE);	/* and the last bit by climbing */
	} else {
		af_hold(cam, AF_DEFAULT);	/* a wall, or too dark */
	}
}

static void af_work(struct work_struct *work)
{
	struct cam *cam = container_of(work, struct cam, af_work);
	struct af_stats *st = &cam->af_stats[0], *prev = &cam->af_stats[1];
	struct af_stats *ref = &cam->af_stats[2];
	struct frame *f;
	bool still;

	if (!READ_ONCE(cam->af_auto))
		return;
	if (xchg(&cam->af_restart, false)) {
		cam->af_scanned = false;
		af_enter(cam, AF_SETTLE);
		af_go(cam, cam->af_last);
		return;
	}
	if (cam->af_wait && cam->af_wait--)
		return;

	f = READ_ONCE(cam->af_frame);
	dma_sync_single_for_cpu(cam->dev, f->mapped, cam->fmt.sizeimage, DMA_FROM_DEVICE);
	*prev = *st;
	af_measure(cam, vb2_plane_vaddr(&f->vb.vb2_buf, 0), st);
	still = af_difference(st, prev) < 160 &&
		abs_diff(st->light, prev->light) < prev->light / 16 &&
		abs_diff(st->contrast, prev->contrast) < prev->contrast / 8;
	cam->af_quiet = still ? cam->af_quiet + 1 : 0;
	dev_dbg(cam->dev, "af: state %d lens %d contrast %llu light %u difference %u\n",
		cam->af, cam->lens, st->contrast, st->light, af_difference(st, prev));

	switch (cam->af) {
	case AF_SETTLE:
		/* The scene and the exposure have to stop changing, but not forever */
		if (cam->af_quiet >= 3 || ++cam->af_count > SENSOR_FPS)
			af_climb(cam, st->contrast);
		break;
	case AF_CLIMB:
		af_climb_step(cam, st->contrast);
		break;
	case AF_SCAN:
		af_scan_step(cam, st->contrast);
		break;
	case AF_HOLD:
		if (!cam->af_held) {
			cam->af_held = true;
			*ref = *st;
			cam->af_light = st->light;
			break;
		}
		if (af_difference(st, ref) > 480) {
			cam->af_count++;
		} else if (abs_diff(st->light, ref->light) > ref->light / 8) {
			/* Only the exposure, and the noise with it: same scene */
			ref->light = st->light;
			ref->contrast = st->contrast;
			cam->af_count = 0;
		} else if (st->contrast * 3 < ref->contrast * 2) {
			cam->af_count++;
		} else {
			cam->af_count = 0;
		}
		/* Focused in the dark, and now it can be seen: look once more */
		if (cam->af_count > 4 ||
		    (cam->af_quiet > 5 && st->light / 2 > cam->af_light)) {
			dev_dbg(cam->dev, "af: the scene changed\n");
			cam->af_scanned = false;
			af_enter(cam, AF_SETTLE);
		}
		break;
	}
	if (cam->af != AF_HOLD)
		cam->af_held = false;
}

/* ---- receiver: the values that delivered packets with a correct CRC ---- */

static void csi_start(struct cam *cam)
{
	const u32 analog = BIT(20) | GENMASK(14, 12) | GENMASK(10, 8) | GENMASK(1, 0);
	const u32 eq = GENMASK(15, 8) | GENMASK(6, 0);
	const u32 timing = GENMASK(25, 8) | BIT(29);
	const u32 lane = 40 << 18 | 64 << 8 | BIT(29);
	const struct { u32 off, mask, val; } cfg[] = {
		{ 0x4040, GENMASK(9, 8) | GENMASK(1, 0), BIT(0) },
		{ 0, analog, BIT(14) | GENMASK(10, 8) },
		{ 0x1000, analog, GENMASK(10, 8) },
		{ 0x14, eq, 0x177 },
		{ 0x1014, eq, 0x177 },
		{ 0xf4, U32_MAX, 0x04340244 },
		{ 0x100, BIT(8) | BIT(0), BIT(8) | BIT(0) },
		{ 0x1100, BIT(8) | BIT(0), BIT(8) | BIT(0) },
		{ 0x20, CSIRX_CAL_EN, 0 },
		{ 0x1020, CSIRX_CAL_EN, 0 },
		{ 0x2004, BIT(31) | 0x777777, BIT(31) | 0x403102 },
		{ 0x2010, GENMASK(23, 16), 40 << 16 },
		{ 0x2020, timing, lane },
		{ 0x2024, timing, lane },
		{ 0x2028, timing, lane },
		{ 0x202c, timing, lane },
		{ 0x20f0, U32_MAX, 0xf1 },
		{ 0x2180, BIT(3), BIT(3) },
		{ 0x2000, GENMASK(11, 8) | GENMASK(1, 0), GENMASK(11, 8) | BIT(0) },
		{ 0x5004, GENMASK(9, 7) | GENMASK(5, 4) | GENMASK(2, 0),
			  BIT(7) | GENMASK(5, 4) | GENMASK(2, 1) },
		{ 0x5008, GENMASK(10, 0), 0 },
		{ 0x5010, GENMASK(31, 11) | GENMASK(9, 8) | GENMASK(4, 0), BIT(8) | 31 },
		{ 0x5000, GENMASK(3, 0), GENMASK(3, 0) },
		{ 0x50e0, BIT(17), BIT(17) },
	};
	void __iomem *csi = cam->csi;
	unsigned int i;

	rmw(csi + CSIRX_TOP_CTRL, 0, CSIRX_TOP_SW_RESET);
	readl(csi + CSIRX_TOP_CTRL);
	udelay(1);
	rmw(csi + CSIRX_TOP_CTRL, CSIRX_TOP_SW_RESET | CSIRX_8PIX_SHARE, 0);

	for (i = 0; i < ARRAY_SIZE(cfg); i++)
		rmw(csi + cfg[i].off, cfg[i].mask, cfg[i].val);
	for (i = 0; cam->trim[cam->s->port] && i < 6; i++) {
		u32 code = cam->trim[cam->s->port] >> (27 - i * 5) & 0x1f;

		rmw(csi + 0x8 + i / 3 * 0x1000 + i % 3 * 4,
		    GENMASK(12, 8) | GENMASK(4, 0), code << 8 | code);
	}
	udelay(200);
	for (i = 0; i < 2; i++) {
		void __iomem *bank = csi + i * 0x1000;

		rmw(bank, 0, CSIRX_BG_CORE);
		readl(bank);
		udelay(30);
		rmw(bank, 0, CSIRX_BG_LPF);
		readl(bank);
		udelay(1);
		rmw(bank + 0x20, 0, CSIRX_CAL_EN);
	}
	writel(U32_MAX, csi + 0x50c8);
}

static void csi_stop(struct cam *cam)
{
	writel(0, cam->csi + 0x5000);
	rmw(cam->csi + 0x20, CSIRX_CAL_EN, 0);
	rmw(cam->csi + 0x1020, CSIRX_CAL_EN, 0);
	rmw(cam->csi, CSIRX_BG_CORE | CSIRX_BG_LPF, 0);
	rmw(cam->csi + 0x1000, CSIRX_BG_CORE | CSIRX_BG_LPF, 0);
	readl(cam->csi + 0x1000);
}

/* ---- SENINF: the interface of the port -> mux 0 -> the CAMSV0 slot ---- */

static void seninf_start(struct cam *cam)
{
	void __iomem *base = cam->seninf;
	void __iomem *mux = base + CAM_MUX(TAG);
	unsigned int shift = TAG % 4 * 8, intf = 2 * cam->s->port;
	int i, page;

	for (i = 0; i < CAM_MUX_NUM; i++)
		rmw(base + CAM_MUX(i) + PCSR_CTRL, PCSR_EN, 0);

	for (i = 0; i < 8; i++)
		writel(0, base + SENINF_CSI2_S(intf, i));
	for (i = 0; i < 4; i++)
		writel(0, base + SENINF_CSI2_CH(intf, i));
	/* Virtual channel 0, RAW10, both interleaved, into group 0 */
	writel(DT_RAW10 << 16 | BIT(4) | BIT(0), base + SENINF_CSI2_S(intf, 0));
	writel(BIT(8), base + SENINF_CSI2_CH(intf, 0));

	rmw(base + SENINF_TOP_CTRL2, 0, BIT(1));
	rmw(base + SENINF_CSI2_CTRL(intf), 0, BIT(0));
	rmw(base + SENINF_CTRL(intf), 0, BIT(0));

	rmw(base + MUX_CTRL_0, 0, BIT(0));
	rmw(base + MUX_CTRL_1, GENMASK(10, 8) | GENMASK(3, 0),
	    PIX_MODE << 8 | MUX_SRC_MIPI);
	rmw(base + MUX_OPT, BIT(17) | BIT(16), BIT(3));
	rmw(base + MUX_CTRL_0, 0, BIT(2) | BIT(1));
	rmw(base + MUX_CTRL_0, BIT(2) | BIT(1), 0);
	rmw(base + SENINF_TOP_MUX_CTRL_0, GENMASK(4, 0), intf);
	rmw(base + MUX_VC_SEL0, GENMASK(7, 0), BIT(7));

	/* The slot has a next and a current page; fill in both */
	for (page = 1; page >= 0; page--) {
		rmw(base + GCSR_DYN_CTRL, GCSR_PAGE_SEL, page ? GCSR_PAGE_SEL : 0);
		rmw(mux + PCSR_OPT, GENMASK(26, 24) | GENMASK(15, 0),
		    (TAG / 4) << 24 | BIT(15) | DT_RAW10 << 8 | BIT(7));
		rmw(mux + PCSR_TAG_VC_SEL, 0xff << shift, BIT(7) << shift);
		rmw(mux + PCSR_TAG_DT_SEL, 0xff << shift,
		    (BIT(7) | DT_RAW10) << shift);
		writel(cam->mode->height << 16 | cam->mode->width, mux + PCSR_CHK_CTL);
		/* Source 0 is the first output of mux 0, now and next */
		rmw(mux + PCSR_CTRL, GENMASK(22, 16) | GENMASK(10, 0),
		    PIX_MODE << 8 | PCSR_EN);
	}
	writel(BIT(8) | BIT(1) | BIT(0), mux + PCSR_IRQ_STATUS);
}

static void seninf_stop(struct cam *cam)
{
	void __iomem *base = cam->seninf;
	unsigned int intf = 2 * cam->s->port;

	rmw(base + CAM_MUX(TAG) + PCSR_CTRL, PCSR_EN, 0);
	rmw(base + MUX_CTRL_0, BIT(0), 0);
	rmw(base + SENINF_CTRL(intf), BIT(0), 0);
	rmw(base + SENINF_CSI2_CTRL(intf), BIT(0), 0);
}

/* ---- CAMSV0 ---- */

static int sv_reset(struct cam *cam)
{
	u32 val;
	int ret;

	writel(0, cam->dma + DMA_SW_RST_CTL);
	writel(1, cam->dma + DMA_SW_RST_CTL);
	ret = readl_poll_timeout(cam->dma + DMA_SW_RST_CTL, val, val & BIT(1), 10, 100000);
	if (ret)
		return dev_err_probe(cam->dev, ret, "write DMA still busy\n");
	writel(0, cam->sv + SV_DCM_DIS);
	writel(0, cam->sv + SV_SW_CTL);
	writel(1, cam->sv + SV_SW_CTL);
	writel(0, cam->dma + DMA_SW_RST_CTL);
	writel(0, cam->sv + SV_SW_CTL);

	writel(0, cam->cq + CQ_SW_RST_CTL);
	writel(1, cam->cq + CQ_SW_RST_CTL);
	ret = readl_poll_timeout(cam->cq + CQ_SW_RST_CTL, val, val & BIT(1), 10, 100000);
	writel(0, cam->cq + CQ_SW_RST_CTL);
	if (ret)
		return dev_err_probe(cam->dev, ret, "command queue DMA still busy\n");
	return 0;
}

static void sv_load(struct cam *cam)
{
	rmw(cam->sv + SV_MODULE_DB, SV_DB_EN, 0);
	rmw(cam->sv + SV_MODULE_DB, 0, SV_DB_EN);
	rmw(cam->sv + SV_PATH_CFG, 0, SV_DB_LOAD_DIS);
	rmw(cam->sv + SV_PATH_CFG, SV_DB_LOAD_DIS, 0);
	readl(cam->sv + SV_PATH_CFG);
}

/* Everything that decides where the engine writes, as the engine sees it */
static bool sv_loaded(struct cam *cam, u32 addr)
{
	return readl(cam->dma_in + DMA_ADDR(TAG)) == addr &&
	       !readl(cam->dma_in + DMA_ADDR_MSB(TAG)) &&
	       FIELD_GET(DMA_STRIDE, readl(cam->dma_in + DMA_BASIC(TAG))) ==
			cam->fmt.bytesperline &&
	       readl(cam->sv_in + SV_GRAB_PXL(TAG)) == cam->mode->width << 16 &&
	       readl(cam->sv_in + SV_GRAB_LIN(TAG)) == cam->mode->height << 16 &&
	       (readl(cam->sv_in + SV_FORMAT(TAG)) & SV_FORMAT_USED) ==
			(SV_FORMAT_RAW10 | SV_FORMAT_8BIT);
}

static int sv_setup(struct cam *cam, u32 addr)
{
	void __iomem *sv = cam->sv, *dma = cam->dma;
	int i, ret;

	/* Physical addresses, and the vendor's limit of requests in flight */
	for (i = 0; i < 3; i++) {
		rmw(cam->larb + LARB_NONSEC_CON(i), LARB_MMU_EN, 0);
		if (readl(cam->larb + LARB_NONSEC_CON(i)) & LARB_MMU_EN)
			return dev_err_probe(cam->dev, -EIO, "port %d keeps its MMU\n", i);
	}
	writel(0x40, cam->larb + LARB_OSTDL(1));
	writel(0x40, cam->larb + LARB_OSTDL(2));

	rmw(sv + SV_VF_CON, GENMASK(1, 0), 0);
	rmw(sv + SV_PATH_CFG, SV_DB_LOAD_DIS, 0);
	ret = sv_reset(cam);
	if (ret)
		return ret;
	rmw(sv + SV_MODULE_DB, SV_DB_EN, 0);
	rmw(sv + SV_SEN_MODE, GENMASK(19, 16) | SV_TG_MODE_OFF | SV_CMOS_EN, 0);
	rmw(sv + SV_TIME_STAMP_CTL, 0, BIT(1));
	writel(0, sv + SV_DCIF_SET);
	writel(0, sv + SV_DCIF_SEL);
	for (i = 0; i < SV_TAGS; i++) {
		writel(0, sv + SV_FBC0(i));
		writel(0, sv + SV_GRAB_PXL(i));
		writel(0, sv + SV_GRAB_LIN(i));
		/* Should another slot ever write, let it be into the same buffer */
		writel(addr, dma + DMA_ADDR(i));
		writel(0, dma + DMA_ADDR_MSB(i));
	}
	for (i = 1; i < 4; i++)
		writel(0, sv + SV_GROUP_TAG(i));
	writel(BIT(TAG), sv + SV_GROUP_TAG(0));
	writel(BIT(TAG), sv + SV_FIRST_TAG);
	writel(BIT(TAG), sv + SV_LAST_TAG);
	writel(BIT(16) | BIT(0), sv + SV_DONE_EN);
	writel(GENMASK(2, 0) << (8 + TAG * 3) | GENMASK(1, 0), sv + SV_ERR_EN);
	writel(BIT(2 + TAG * 4), sv + SV_SOF_EN);
	rmw(sv + SV_ERR_CTL, 0, SV_GRAB_ERR_EN);

	/* Vendor FIFO thresholds for this engine */
	writel(0x84430332, dma + DMA_CON3_IMG);
	writel(0x12210110, dma + DMA_CON2_IMG);
	writel(0x12210110, dma + DMA_CON1_IMG);
	writel(0x81100000, dma + DMA_CON4_IMG);
	writel(0x82aa01ff, dma + DMA_CON3_IMG2);
	writel(0x115500aa, dma + DMA_CON2_IMG2);
	writel(0x115500aa, dma + DMA_CON1_IMG2);
	writel(0x80aa0000, dma + DMA_CON4_IMG2);

	writel(cam->mode->width << 16, sv + SV_GRAB_PXL(TAG));
	writel(cam->mode->height << 16, sv + SV_GRAB_LIN(TAG));
	writel(SV_FORMAT_RAW10 | SV_FORMAT_8BIT, sv + SV_FORMAT(TAG));
	rmw(dma + DMA_BASIC(TAG), DMA_STRIDE, FIELD_PREP(DMA_STRIDE, cam->fmt.bytesperline));
	writel(BIT(TAG), sv + SV_DMA_EN_IMG);
	writel(SV_FBC_EN, sv + SV_FBC0(TAG));

	sv_load(cam);
	if (sv_loaded(cam, addr))
		return 0;
	rmw(sv + SV_MODULE_DB, 0, SV_DB_LOAD_FORCE);
	readl(sv + SV_MODULE_DB);
	udelay(10);
	if (sv_loaded(cam, addr))
		return 0;
	return dev_err_probe(cam->dev, -EIO, "settings not loaded, DMA not started\n");
}

static int sv_stop(struct cam *cam)
{
	void __iomem *sv = cam->sv;
	int i, ret;

	writel(1, sv + SV_DCM_DIS);
	writel(0, sv + SV_DONE_EN);
	writel(0, sv + SV_ERR_EN);
	writel(0, sv + SV_SOF_EN);
	for (i = 0; i < SV_TAGS; i++) {
		writel(0, cam->sv_in + SV_GRAB_PXL(i));
		writel(0, cam->sv_in + SV_GRAB_LIN(i));
	}
	rmw(sv + SV_SEN_MODE, 0, SV_TG_MODE_OFF);
	rmw(sv + SV_VF_CON, SV_VFDATA_EN, 0);
	rmw(sv + SV_PATH_CFG, 0, SV_DB_LOAD_DIS);
	rmw(sv + SV_PATH_CFG, SV_DB_LOAD_DIS, 0);
	rmw(sv + SV_SEN_MODE, SV_CMOS_EN, 0);
	ret = sv_reset(cam);
	writel(0, sv + SV_DMA_EN_IMG);
	writel(0, sv + SV_FBC0(TAG));
	sv_load(cam);
	return ret;
}

/* ---- frames ---- */

static u32 frame_addr(struct frame *f)
{
	return lower_32_bits(vb2_dma_contig_plane_dma_addr(&f->vb.vb2_buf, 0));
}

static struct frame *next_frame(struct cam *cam)
{
	struct frame *f = list_first_entry_or_null(cam->queued, struct frame, list);

	if (f)
		list_del(&f->list);
	return f;
}

/*
 * The address written during a frame is taken at the start of the next one.
 * With nothing queued the same buffer is written again, and is not returned.
 * Every line gets here: the status registers clear on read.
 */
static irqreturn_t cam_irq(int irq, void *data)
{
	struct cam *cam = data;
	struct frame *f;
	u32 done, err, sof;

	guard(spinlock)(&cam->slock);
	done = readl(cam->sv + SV_DONE) & (BIT(16) | BIT(0));
	err = readl(cam->sv + SV_ERR);
	sof = readl(cam->sv + SV_SOF) & BIT(2 + TAG * 4);

	if (err)
		cam->errors++;
	if (done && cam->cur) {
		f = cam->cur;
		if (f != cam->next) {
			cam->cur = NULL;
			f->vb.sequence = cam->sequence;
			f->vb.field = V4L2_FIELD_NONE;
			vb2_set_plane_payload(&f->vb.vb2_buf, 0, cam->fmt.sizeimage);
			if (cam->n == REAR && READ_ONCE(cam->af_auto)) {
				WRITE_ONCE(cam->af_frame, f);
				schedule_work(&cam->af_work);
			}
			vb2_buffer_done(&f->vb.vb2_buf, VB2_BUF_STATE_DONE);
		} else {
			cam->dropped++;
		}
	}
	if (sof && cam->next) {
		if (cam->cur && cam->cur != cam->next) {
			/* The end of the frame was missed: use the buffer again */
			list_add_tail(&cam->cur->list, cam->queued);
			cam->dropped++;
		}
		cam->cur = cam->next;
		cam->cur->vb.vb2_buf.timestamp = ktime_get_ns();
		cam->sequence++;
		if (readl(cam->dma_in + DMA_ADDR(TAG)) != frame_addr(cam->cur))
			cam->misses++;
		cam->next = next_frame(cam) ?: cam->cur;
		writel(frame_addr(cam->next), cam->dma + DMA_ADDR(TAG));
		rmw(cam->sv + SV_FBC0(TAG), 0, SV_FBC_RCNT_INC);
	}
	return done || err || sof ? IRQ_HANDLED : IRQ_NONE;
}

/*
 * The writes cross both SMI commons and the MDP IOMMU. Nothing else holds
 * their clocks while the screen is off. They have to run before the camera
 * is powered and until it is off again, as both ends of the bus take part in
 * that; otherwise the writes may stall in the SMI common until a reboot.
 */
static const char * const path_nodes[] = {
	"/soc/smi@1e80f000", "/soc/smi@1e801000", "/soc/iommu@1e810000",
};

static void path_off(struct cam *cam, int i)
{
	while (--i >= 0)
		pm_runtime_put_sync(cam->path[i]);
}

static int path_on(struct cam *cam)
{
	int i, ret;

	for (i = 0; i < ARRAY_SIZE(path_nodes); i++) {
		ret = pm_runtime_resume_and_get(cam->path[i]);
		if (ret < 0) {
			path_off(cam, i);
			return ret;
		}
	}
	return 0;
}

/*
 * The clock driver has no gate for this mux: a hardware voter shared with the
 * video coprocessor drives it. The bootloader leaves it open without a vote,
 * and it closes as soon as the video decoder powers up. With the engine
 * running that means a bus error at the next access to its registers.
 */
static void clock_unvote(struct cam *cam)
{
	mutex_lock(&cam->vote_lock);
	if (!--cam->votes)
		regmap_write(cam->hwv, HWV_CAM_CLR, CAM_MUX_PDN);
	mutex_unlock(&cam->vote_lock);
}

static int clock_vote(struct cam *cam)
{
	u32 val;
	int ret = 0;

	mutex_lock(&cam->vote_lock);
	if (cam->votes)
		goto out;
	regmap_write(cam->hwv, HWV_CAM_SET, CAM_MUX_PDN);
	ret = regmap_read_poll_timeout(cam->hwv, HWV_CAM_SET, val,
				       val & CAM_MUX_PDN, 5, 10000);
	if (!ret)
		ret = regmap_read_poll_timeout(cam->hwv, HWV_CAM_DONE, val,
					       val & CAM_MUX_PDN, 5, 10000);
	if (!ret)
		ret = regmap_read_poll_timeout(cam->topckgen, TOP_CLK_CFG_21, val,
					       !(val & CAM_MUX_PDN), 5, 10000);
	if (ret) {
		dev_err(cam->dev, "the voter did not open the camera clock: %d\n", ret);
		regmap_write(cam->hwv, HWV_CAM_CLR, CAM_MUX_PDN);
	}
out:
	if (!ret)
		cam->votes++;
	mutex_unlock(&cam->vote_lock);
	return ret;
}

static int stream_start(struct cam *cam)
{
	struct camera *c = &cam->cameras[cam->n];
	int i, up, ret;

	ret = clock_vote(cam);
	if (ret)
		return ret;
	ret = path_on(cam);
	if (ret)
		goto vote;
	for (up = 0; up < cam->pds->num_pds; up++) {
		ret = pm_runtime_resume_and_get(cam->pds->pd_devs[up]);
		if (ret < 0)
			goto domains;
	}
	ret = clk_bulk_prepare_enable(cam->num_clks - 2, cam->clks + 2);
	if (ret)
		goto domains;

	/* The engine is checked first, before any pixel can reach it */
	ret = sv_setup(cam, frame_addr(cam->next));
	if (ret)
		goto engine;
	csi_start(cam);
	seninf_start(cam);

	ret = sensor_on(cam);
	if (ret)
		goto receiver;
	ret = sensor_setup(cam);
	if (ret)
		goto sensor;
	if (cam->n == REAR)
		lens_init(cam);
	cam->af_runs = 0;
	cam->af_scans = 0;
	cam->af_restart = true;
	mutex_lock(c->hdl.lock);
	c->powered = true;
	ret = __v4l2_ctrl_handler_setup(&c->hdl);
	mutex_unlock(c->hdl.lock);
	if (!ret)
		ret = sensor_write(cam, SENSOR_MODE_SELECT, 1);
	if (ret)
		goto controls;
	msleep(2 * 34);		/* the first frames are not good ones */

	/* Drop what the status registers hold from before */
	readl(cam->sv + SV_SOF);
	readl(cam->sv + SV_DONE);
	readl(cam->sv + SV_ERR);
	for (i = 0; i < ARRAY_SIZE(cam->irq); i++)
		enable_irq(cam->irq[i]);
	rmw(cam->sv + SV_SEN_MODE, 0, SV_CMOS_EN);
	rmw(cam->sv + SV_FBC0(TAG), 0, SV_FBC_RCNT_INC);
	rmw(cam->sv + SV_VF_CON, 0, SV_VFDATA_EN);
	return 0;

controls:
	mutex_lock(c->hdl.lock);
	c->powered = false;
	mutex_unlock(c->hdl.lock);
sensor:
	sensor_off(cam);
receiver:
	seninf_stop(cam);
	csi_stop(cam);
engine:
	sv_stop(cam);		/* it never ran: nothing can be pending */
	clk_bulk_disable_unprepare(cam->num_clks - 2, cam->clks + 2);
domains:
	while (--up >= 0)
		pm_runtime_put_sync_suspend(cam->pds->pd_devs[up]);
	path_off(cam, ARRAY_SIZE(path_nodes));
vote:
	clock_unvote(cam);
	return ret;
}

static void stream_stop(struct cam *cam)
{
	struct camera *c = &cam->cameras[cam->n];
	int i, lens, ret;

	mutex_lock(c->hdl.lock);
	c->powered = false;
	mutex_unlock(c->hdl.lock);
	ret = sensor_write(cam, SENSOR_MODE_SELECT, 0);
	if (ret)
		dev_err(cam->dev, "sensor standby: %d\n", ret);
	/* Let the frame in flight end before the receiver goes away */
	msleep(50);
	for (i = 0; i < ARRAY_SIZE(cam->irq); i++)
		disable_irq(cam->irq[i]);
	cancel_work_sync(&cam->af_work);
	lens = cam->lens;
	if (cam->n == REAR)
		lens_move(cam, LENS_REST);
	sensor_off(cam);

	ret = sv_stop(cam);
	seninf_stop(cam);
	csi_stop(cam);
	dev_info(cam->dev, "%s: %u frames, %u dropped, %u misplaced, %u errors\n",
		 cam->s->name, cam->sequence, cam->dropped, cam->misses, cam->errors);
	if (cam->n == REAR)
		dev_info(cam->dev, "lens at %d, focused %u times, %u full scans, moved %d\n",
			 lens, cam->af_runs, cam->af_scans, cam->lens_travel);
	if (ret) {
		/* Cutting the power under pending writes takes the bus down */
		cam->stuck = true;
		__module_get(THIS_MODULE);
		dev_err(cam->dev, "writes pending, left powered: reboot to use the cameras\n");
		return;
	}
	clk_bulk_disable_unprepare(cam->num_clks - 2, cam->clks + 2);
	for (i = cam->pds->num_pds - 1; i >= 0; i--)
		pm_runtime_put_sync_suspend(cam->pds->pd_devs[i]);
	path_off(cam, ARRAY_SIZE(path_nodes));
	clock_unvote(cam);
}

/* ---- buffer queue ---- */

static struct frame *to_frame(struct vb2_buffer *vb)
{
	return container_of(to_vb2_v4l2_buffer(vb), struct frame, vb);
}

static int cam_queue_setup(struct vb2_queue *q, unsigned int *num_buffers,
			   unsigned int *num_planes, unsigned int sizes[],
			   struct device *alloc_devs[])
{
	struct camera *c = vb2_get_drv_priv(q);

	if (*num_planes)
		return sizes[0] < c->fmt.sizeimage ? -EINVAL : 0;
	*num_planes = 1;
	sizes[0] = c->fmt.sizeimage;
	return 0;
}

static int cam_buf_init(struct vb2_buffer *vb)
{
	struct cam *cam = ((struct camera *)vb2_get_drv_priv(vb->vb2_queue))->cam;
	struct iommu_domain *domain = iommu_get_domain_for_dev(cam->codec);
	dma_addr_t addr = vb2_dma_contig_plane_dma_addr(vb, 0);
	size_t off, size = PAGE_ALIGN(vb2_plane_size(vb, 0));
	int ret;

	if (upper_32_bits(addr + size) || !IS_ALIGNED(addr, PAGE_SIZE))
		return -EINVAL;
	if (!domain || !(domain->type & __IOMMU_DOMAIN_PAGING))
		return -ENODEV;
	for (off = 0; off < size; off += PAGE_SIZE)
		if (iommu_iova_to_phys(domain, addr + off))
			return -EBUSY;
	ret = iommu_map(domain, addr, addr, size, IOMMU_READ | IOMMU_WRITE, GFP_KERNEL);
	if (ret)
		return ret;
	to_frame(vb)->mapped = addr;
	/* The kernel's view of it, for the focus: made here as it may sleep */
	if (!vb2_plane_vaddr(vb, 0)) {
		iommu_unmap(domain, addr, size);
		return -ENOMEM;
	}
	return 0;
}

static void cam_buf_cleanup(struct vb2_buffer *vb)
{
	struct cam *cam = ((struct camera *)vb2_get_drv_priv(vb->vb2_queue))->cam;
	size_t size = PAGE_ALIGN(vb2_plane_size(vb, 0));

	if (iommu_unmap(iommu_get_domain_for_dev(cam->codec),
			to_frame(vb)->mapped, size) != size)
		dev_err(cam->dev, "buffer not fully unmapped\n");
}

static int cam_buf_prepare(struct vb2_buffer *vb)
{
	struct camera *c = vb2_get_drv_priv(vb->vb2_queue);

	return vb2_plane_size(vb, 0) < c->fmt.sizeimage ? -EINVAL : 0;
}

static void cam_buf_queue(struct vb2_buffer *vb)
{
	struct camera *c = vb2_get_drv_priv(vb->vb2_queue);

	guard(spinlock_irqsave)(&c->cam->slock);
	list_add_tail(&to_frame(vb)->list, &c->queued);
}

static void return_queued(struct camera *c, enum vb2_buffer_state state)
{
	struct frame *f, *tmp;

	guard(spinlock_irqsave)(&c->cam->slock);
	list_for_each_entry_safe(f, tmp, &c->queued, list) {
		list_del(&f->list);
		vb2_buffer_done(&f->vb.vb2_buf, state);
	}
}

/* Takes back the frames the hardware had, to be the next ones again */
static void take_frames(struct cam *cam, struct camera *c)
{
	guard(spinlock_irqsave)(&cam->slock);
	if (cam->next)
		list_add(&cam->next->list, &c->queued);
	if (cam->cur && cam->cur != cam->next)
		list_add(&cam->cur->list, &c->queued);
	cam->cur = NULL;
	cam->next = NULL;
}

/*
 * The sensor takes 0.14 s to start. PipeWire loses track of a camera that is
 * closed while its start still blocks, and never starts it again.
 */
static void start_work(struct work_struct *work)
{
	struct cam *cam = container_of(work, struct cam, start_work);

	cam->start_ret = stream_start(cam);
	if (cam->start_ret) {
		dev_err(cam->dev, "%s does not start: %d\n", cam->s->name, cam->start_ret);
		vb2_queue_error(&cam->cameras[cam->n].vbq);
	}
}

/* There are frames queued: new ones, or those it had when it was paused */
static void camera_run(struct camera *c)
{
	struct cam *cam = c->cam;

	cam->n = c - cam->cameras;
	cam->s = &sensors[cam->n];
	cam->mode = c->mode;
	cam->fmt = c->fmt;
	cam->csi = cam->ana + CSIRX_PORT(cam->s->port);
	cam->sequence = c->sequence;
	cam->dropped = 0;
	cam->misses = 0;
	cam->errors = 0;
	scoped_guard(spinlock_irqsave, &cam->slock) {
		cam->queued = &c->queued;
		cam->next = next_frame(cam);
	}
	if (cam->stuck || WARN_ON(!cam->next)) {
		take_frames(cam, c);
		vb2_queue_error(&c->vbq);
		return;
	}
	cam->active = c;
	schedule_work(&cam->start_work);
}

static void camera_pause(struct camera *c)
{
	struct cam *cam = c->cam;

	flush_work(&cam->start_work);
	if (!cam->start_ret)
		stream_stop(cam);
	c->sequence = cam->sequence;
	take_frames(cam, c);
	cam->active = NULL;
}

/*
 * One camera at a time. Programs that switch cameras start the new one before
 * they stop the old one, and do not recover if that fails: the last one to
 * start gets the hardware, and the other one waits without frames.
 */
static int cam_start_streaming(struct vb2_queue *q, unsigned int count)
{
	struct camera *c = vb2_get_drv_priv(q);
	struct cam *cam = c->cam;
	int ret;

	mutex_lock(c->hdl.lock);
	c->streaming = true;		/* its mode is fixed from here */
	mutex_unlock(c->hdl.lock);
	c->sequence = 0;
	/* Checks the link: the formats of both ends are the same */
	ret = cam->stuck ? -EIO : video_device_pipeline_alloc_start(&c->vdev);
	if (ret) {
		c->streaming = false;
		return_queued(c, VB2_BUF_STATE_QUEUED);
		return ret;
	}
	if (cam->active)
		camera_pause(cam->active);
	camera_run(c);
	return 0;
}

static void cam_stop_streaming(struct vb2_queue *q)
{
	struct camera *c = vb2_get_drv_priv(q);
	struct cam *cam = c->cam;
	struct camera *other = &cam->cameras[c == &cam->cameras[REAR] ? FRONT : REAR];
	bool active = cam->active == c;

	if (active)
		camera_pause(c);
	video_device_pipeline_stop(&c->vdev);
	c->streaming = false;
	return_queued(c, VB2_BUF_STATE_ERROR);
	if (active && other->streaming)
		camera_run(other);
}

static const struct vb2_ops cam_vb2_ops = {
	.queue_setup = cam_queue_setup,
	.buf_init = cam_buf_init,
	.buf_cleanup = cam_buf_cleanup,
	.buf_prepare = cam_buf_prepare,
	.buf_queue = cam_buf_queue,
	.start_streaming = cam_start_streaming,
	.stop_streaming = cam_stop_streaming,
};

/* ---- video node ---- */

static void cam_adjust(struct camera *c, struct v4l2_pix_format *f)
{
	const struct mode *full = &sensors[c - c->cam->cameras].modes[1];

	f->pixelformat = V4L2_PIX_FMT_SBGGR8;
	f->width = clamp(ALIGN(f->width, 8), 64U, full->width);
	f->height = clamp(ALIGN(f->height, 2), 64U, full->height);
	f->bytesperline = ALIGN(clamp(f->bytesperline, f->width, 8192U), 16);
	f->sizeimage = f->bytesperline * f->height;
	f->field = V4L2_FIELD_NONE;
	f->colorspace = V4L2_COLORSPACE_RAW;
	f->ycbcr_enc = V4L2_YCBCR_ENC_DEFAULT;
	f->quantization = V4L2_QUANTIZATION_DEFAULT;
	f->xfer_func = V4L2_XFER_FUNC_DEFAULT;
}

static int cam_querycap(struct file *file, void *fh, struct v4l2_capability *cap)
{
	strscpy(cap->driver, "tb375fc-camera");
	strscpy(cap->card, "TB375FC cameras");
	return 0;
}

static int cam_enum_fmt(struct file *file, void *fh, struct v4l2_fmtdesc *f)
{
	if (f->index || (f->mbus_code && f->mbus_code != SENSOR_CODE))
		return -EINVAL;
	f->pixelformat = V4L2_PIX_FMT_SBGGR8;
	return 0;
}

static int cam_enum_framesizes(struct file *file, void *fh, struct v4l2_frmsizeenum *f)
{
	struct camera *c = video_drvdata(file);
	const struct mode *full = &sensors[c - c->cam->cameras].modes[1];

	if (f->index || f->pixel_format != V4L2_PIX_FMT_SBGGR8)
		return -EINVAL;
	f->type = V4L2_FRMSIZE_TYPE_STEPWISE;
	f->stepwise.min_width = 64;
	f->stepwise.max_width = full->width;
	f->stepwise.step_width = 8;
	f->stepwise.min_height = 64;
	f->stepwise.max_height = full->height;
	f->stepwise.step_height = 2;
	return 0;
}

static int cam_g_fmt(struct file *file, void *fh, struct v4l2_format *f)
{
	struct camera *c = video_drvdata(file);

	f->fmt.pix = c->fmt;
	return 0;
}

static int cam_try_fmt(struct file *file, void *fh, struct v4l2_format *f)
{
	cam_adjust(video_drvdata(file), &f->fmt.pix);
	return 0;
}

static int cam_s_fmt(struct file *file, void *fh, struct v4l2_format *f)
{
	struct camera *c = video_drvdata(file);

	if (vb2_is_busy(&c->vbq))
		return -EBUSY;
	cam_adjust(c, &f->fmt.pix);
	c->fmt = f->fmt.pix;
	return 0;
}

/* Software reads every pixel: uncached memory would be several times slower */
static int cam_reqbufs(struct file *file, void *fh, struct v4l2_requestbuffers *p)
{
	p->flags |= V4L2_MEMORY_FLAG_NON_COHERENT;
	return vb2_ioctl_reqbufs(file, fh, p);
}

static int cam_create_bufs(struct file *file, void *fh, struct v4l2_create_buffers *p)
{
	p->flags |= V4L2_MEMORY_FLAG_NON_COHERENT;
	return vb2_ioctl_create_bufs(file, fh, p);
}

static const struct v4l2_ioctl_ops cam_ioctl_ops = {
	.vidioc_querycap = cam_querycap,
	.vidioc_enum_fmt_vid_cap = cam_enum_fmt,
	.vidioc_enum_framesizes = cam_enum_framesizes,
	.vidioc_g_fmt_vid_cap = cam_g_fmt,
	.vidioc_try_fmt_vid_cap = cam_try_fmt,
	.vidioc_s_fmt_vid_cap = cam_s_fmt,
	.vidioc_reqbufs = cam_reqbufs,
	.vidioc_create_bufs = cam_create_bufs,
	.vidioc_prepare_buf = vb2_ioctl_prepare_buf,
	.vidioc_querybuf = vb2_ioctl_querybuf,
	.vidioc_qbuf = vb2_ioctl_qbuf,
	.vidioc_dqbuf = vb2_ioctl_dqbuf,
	.vidioc_expbuf = vb2_ioctl_expbuf,
	.vidioc_streamon = vb2_ioctl_streamon,
	.vidioc_streamoff = vb2_ioctl_streamoff,
};

static const struct v4l2_file_operations cam_fops = {
	.owner = THIS_MODULE,
	.open = v4l2_fh_open,
	.release = vb2_fop_release,
	.poll = vb2_fop_poll,
	.mmap = vb2_fop_mmap,
	.unlocked_ioctl = video_ioctl2,
};

static int cam_link_validate(struct media_link *link)
{
	struct camera *c = container_of(link->source->entity, struct camera, sd.entity);

	if (c->mode->width != c->fmt.width || c->mode->height != c->fmt.height)
		return -EPIPE;
	return 0;
}

static const struct media_entity_operations cam_entity_ops = {
	.link_validate = cam_link_validate,
};

/* ---- sensor subdevices ---- */

static struct camera *to_camera(struct v4l2_subdev *sd)
{
	return container_of(sd, struct camera, sd);
}

static const struct sensor *camera_sensor(struct camera *c)
{
	return &sensors[c - c->cam->cameras];
}

static int camera_s_ctrl(struct v4l2_ctrl *ctrl)
{
	struct camera *c = container_of(ctrl->handler, struct camera, hdl);
	struct cam *cam = c->cam;
	u32 val;

	switch (ctrl->id) {
	case V4L2_CID_FOCUS_AUTO:
		if (ctrl->val && !cam->af_auto) {
			if (c->powered)		/* go on from there */
				cam->af_last = cam->lens;
			WRITE_ONCE(cam->af_restart, true);
		}
		WRITE_ONCE(cam->af_auto, ctrl->val);
		return 0;
	case V4L2_CID_FOCUS_ABSOLUTE:
		if (c->powered && !cam->af_auto) {
			cancel_work_sync(&cam->af_work);
			lens_move(cam, ctrl->val);
		}
		return 0;
	}
	if (!c->powered)
		return 0;
	switch (ctrl->id) {
	case V4L2_CID_EXPOSURE:
		val = ctrl->val << cam->s->exposure_shift;
		return sensor_write(cam, cam->s->exposure_reg, val >> 16) ?:
		       sensor_write(cam, cam->s->exposure_reg + 1, val >> 8) ?:
		       sensor_write(cam, cam->s->exposure_reg + 2, val);
	case V4L2_CID_ANALOGUE_GAIN:
		return cam->s->set_gain(cam, ctrl->val);
	}
	return 0;
}

static const struct v4l2_ctrl_ops camera_ctrl_ops = {
	.s_ctrl = camera_s_ctrl,
};

static void camera_fill(const struct mode *m, struct v4l2_mbus_framefmt *f)
{
	*f = (struct v4l2_mbus_framefmt) {
		.width = m->width, .height = m->height, .code = SENSOR_CODE,
		.field = V4L2_FIELD_NONE, .colorspace = V4L2_COLORSPACE_RAW,
	};
}

static int camera_enum_code(struct v4l2_subdev *sd, struct v4l2_subdev_state *state,
			    struct v4l2_subdev_mbus_code_enum *code)
{
	if (code->index)
		return -EINVAL;
	code->code = SENSOR_CODE;
	return 0;
}

static int camera_enum_size(struct v4l2_subdev *sd, struct v4l2_subdev_state *state,
			    struct v4l2_subdev_frame_size_enum *fse)
{
	const struct sensor *s = camera_sensor(to_camera(sd));

	if (fse->index >= 1 + full_size || fse->code != SENSOR_CODE)
		return -EINVAL;
	fse->min_width = s->modes[fse->index].width;
	fse->max_width = fse->min_width;
	fse->min_height = s->modes[fse->index].height;
	fse->max_height = fse->min_height;
	return 0;
}

static int camera_set_fmt(struct v4l2_subdev *sd,
			  struct v4l2_subdev_state *state, struct v4l2_subdev_format *fmt)
{
	struct camera *c = to_camera(sd);
	const struct sensor *s = camera_sensor(c);
	const struct mode *m;

	m = v4l2_find_nearest_size(s->modes, 1 + full_size, width, height,
				   fmt->format.width, fmt->format.height);
	if (fmt->which == V4L2_SUBDEV_FORMAT_ACTIVE) {
		if (c->streaming)
			return -EBUSY;
		c->mode = m;
		__v4l2_ctrl_modify_range(c->hblank, s->line - m->width,
					 s->line - m->width, 1, s->line - m->width);
		__v4l2_ctrl_modify_range(c->vblank, s->lines - m->height,
					 s->lines - m->height, 1, s->lines - m->height);
	}
	camera_fill(m, &fmt->format);
	*v4l2_subdev_state_get_format(state, 0) = fmt->format;
	return 0;
}

/* Both modes read the whole array */
static int camera_get_selection(struct v4l2_subdev *sd,
				struct v4l2_subdev_state *state,
				struct v4l2_subdev_selection *sel)
{
	const struct sensor *s = camera_sensor(to_camera(sd));

	switch (sel->target) {
	case V4L2_SEL_TGT_CROP:
	case V4L2_SEL_TGT_CROP_DEFAULT:
	case V4L2_SEL_TGT_CROP_BOUNDS:
	case V4L2_SEL_TGT_NATIVE_SIZE:
		sel->r = (struct v4l2_rect) {
			.width = s->modes[1].width, .height = s->modes[1].height,
		};
		return 0;
	}
	return -EINVAL;
}

static int camera_init_state(struct v4l2_subdev *sd, struct v4l2_subdev_state *state)
{
	camera_fill(to_camera(sd)->mode, v4l2_subdev_state_get_format(state, 0));
	return 0;
}

static const struct v4l2_subdev_pad_ops camera_pad_ops = {
	.enum_mbus_code = camera_enum_code,
	.enum_frame_size = camera_enum_size,
	.get_fmt = v4l2_subdev_get_fmt,
	.set_fmt = camera_set_fmt,
	.get_selection = camera_get_selection,
};

static const struct v4l2_subdev_ops camera_ops = {
	.pad = &camera_pad_ops,
};

static const struct v4l2_subdev_internal_ops camera_internal_ops = {
	.init_state = camera_init_state,
};

static int camera_register_node(struct camera *c)
{
	struct cam *cam = c->cam;
	int ret;

	INIT_LIST_HEAD(&c->queued);
	c->fmt.width = c->mode->width;
	c->fmt.height = c->mode->height;
	cam_adjust(c, &c->fmt);
	c->vbq = (struct vb2_queue) {
		.type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
		/* Buffers from elsewhere may be scattered: only our own */
		.io_modes = VB2_MMAP,
		.dev = cam->dev, .drv_priv = c, .lock = &cam->lock,
		.buf_struct_size = sizeof(struct frame),
		.ops = &cam_vb2_ops, .mem_ops = &vb2_dma_contig_memops,
		.timestamp_flags = V4L2_BUF_FLAG_TIMESTAMP_MONOTONIC |
				   V4L2_BUF_FLAG_TSTAMP_SRC_SOE,
		.min_queued_buffers = 2, .allow_cache_hints = 1,
	};
	ret = vb2_queue_init(&c->vbq);
	if (ret)
		return ret;
	c->vpad.flags = MEDIA_PAD_FL_SINK | MEDIA_PAD_FL_MUST_CONNECT;
	c->vdev.entity.ops = &cam_entity_ops;
	ret = media_entity_pads_init(&c->vdev.entity, 1, &c->vpad);
	if (ret)
		return ret;
	snprintf(c->vdev.name, sizeof(c->vdev.name), "tb375fc-camera %s",
		 c == &cam->cameras[REAR] ? "rear" : "front");
	c->vdev.fops = &cam_fops;
	c->vdev.ioctl_ops = &cam_ioctl_ops;
	c->vdev.release = video_device_release_empty;
	c->vdev.v4l2_dev = &cam->v4l2;
	c->vdev.queue = &c->vbq;
	c->vdev.lock = &cam->lock;
	c->vdev.device_caps = V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_STREAMING | V4L2_CAP_IO_MC;
	video_set_drvdata(&c->vdev, c);
	ret = video_register_device(&c->vdev, VFL_TYPE_VIDEO, -1);
	if (ret)
		goto pad;
	ret = media_create_pad_link(&c->sd.entity, 0, &c->vdev.entity, 0,
				    MEDIA_LNK_FL_ENABLED | MEDIA_LNK_FL_IMMUTABLE);
	if (!ret)
		return 0;
	vb2_video_unregister_device(&c->vdev);
pad:
	media_entity_cleanup(&c->vdev.entity);
	return ret;
}

static void camera_unregister(struct camera *c)
{
	vb2_video_unregister_device(&c->vdev);
	media_entity_cleanup(&c->vdev.entity);
	v4l2_device_unregister_subdev(&c->sd);
	v4l2_subdev_cleanup(&c->sd);
	media_entity_cleanup(&c->sd.entity);
	v4l2_ctrl_handler_free(&c->hdl);
	i2c_unregister_device(c->client);
}

static int camera_register(struct cam *cam, unsigned int n)
{
	const struct sensor *s = &sensors[n];
	struct camera *c = &cam->cameras[n];
	struct i2c_board_info info = { .type = "tb375fc-sensor", .addr = SENSOR_ADDR };
	struct v4l2_fwnode_device_properties props;
	struct v4l2_ctrl_handler *hdl = &c->hdl;
	struct device_node *np;
	struct v4l2_ctrl *rate;
	int ret;

	c->cam = cam;
	c->mode = &s->modes[0];
	/* A device of its own: libcamera names the camera after its node */
	np = of_get_child_by_name(cam->dev->of_node, n == REAR ? "rear" : "front");
	if (!np)
		return -ENODEV;
	info.fwnode = of_fwnode_handle(np);
	c->client = i2c_new_client_device(cam->i2c[n], &info);
	of_node_put(np);
	if (IS_ERR(c->client))
		return PTR_ERR(c->client);

	v4l2_ctrl_handler_init(hdl, 10);
	rate = v4l2_ctrl_new_std(hdl, NULL, V4L2_CID_PIXEL_RATE, 1, S64_MAX, 1,
				 (s64)s->line * s->lines * SENSOR_FPS);
	c->hblank = v4l2_ctrl_new_std(hdl, NULL, V4L2_CID_HBLANK, s->line - c->mode->width,
				      s->line - c->mode->width, 1, s->line - c->mode->width);
	c->vblank = v4l2_ctrl_new_std(hdl, NULL, V4L2_CID_VBLANK, s->lines - c->mode->height,
				      s->lines - c->mode->height, 1,
				      s->lines - c->mode->height);
	v4l2_ctrl_new_std(hdl, &camera_ctrl_ops, V4L2_CID_EXPOSURE, 4, s->lines - 16, 1,
			  s->lines - 16);
	v4l2_ctrl_new_std(hdl, &camera_ctrl_ops, V4L2_CID_ANALOGUE_GAIN, GAIN_1X,
			  s->gain_max, 1, GAIN_1X);
	if (n == REAR) {
		v4l2_ctrl_new_std(hdl, &camera_ctrl_ops, V4L2_CID_FOCUS_AUTO, 0, 1, 1, 1);
		v4l2_ctrl_new_std(hdl, &camera_ctrl_ops, V4L2_CID_FOCUS_ABSOLUTE,
				  0, LENS_MAX, 1, LENS_REST);
		cam->af_auto = true;
	}
	ret = v4l2_fwnode_device_parse(&c->client->dev, &props);
	if (!ret)
		ret = v4l2_ctrl_new_fwnode_properties(hdl, &camera_ctrl_ops, &props);
	if (ret || hdl->error) {
		ret = ret ?: hdl->error;
		goto handler;
	}
	rate->flags |= V4L2_CTRL_FLAG_READ_ONLY;
	c->hblank->flags |= V4L2_CTRL_FLAG_READ_ONLY;
	c->vblank->flags |= V4L2_CTRL_FLAG_READ_ONLY;

	v4l2_subdev_init(&c->sd, &camera_ops);
	c->sd.internal_ops = &camera_internal_ops;
	c->sd.owner = THIS_MODULE;
	c->sd.dev = &c->client->dev;
	c->sd.flags |= V4L2_SUBDEV_FL_HAS_DEVNODE;
	c->sd.ctrl_handler = hdl;
	c->sd.state_lock = hdl->lock;
	c->sd.entity.function = MEDIA_ENT_F_CAM_SENSOR;
	snprintf(c->sd.name, sizeof(c->sd.name), "%s %s", s->name, dev_name(&c->client->dev));
	c->pad.flags = MEDIA_PAD_FL_SOURCE;
	ret = media_entity_pads_init(&c->sd.entity, 1, &c->pad);
	if (ret)
		goto handler;
	ret = v4l2_subdev_init_finalize(&c->sd);
	if (ret)
		goto entity;
	ret = v4l2_device_register_subdev(&cam->v4l2, &c->sd);
	if (ret)
		goto subdev;
	ret = camera_register_node(c);
	if (!ret)
		return 0;
	v4l2_device_unregister_subdev(&c->sd);
subdev:
	v4l2_subdev_cleanup(&c->sd);
entity:
	media_entity_cleanup(&c->sd.entity);
handler:
	v4l2_ctrl_handler_free(hdl);
	i2c_unregister_device(c->client);
	return ret;
}

/* ---- device ---- */

static void cam_put_i2c(void *data)
{
	i2c_put_adapter(data);
}

static void cam_put_device(void *data)
{
	put_device(data);
}

static int cam_get_device(struct cam *cam, const char *path, struct device **out)
{
	struct device_node *np = of_find_node_by_path(path);
	struct platform_device *pdev = np ? of_find_device_by_node(np) : NULL;

	of_node_put(np);
	if (!pdev)
		return dev_err_probe(cam->dev, -EPROBE_DEFER, "%s\n", path);
	*out = &pdev->dev;
	return devm_add_action_or_reset(cam->dev, cam_put_device, *out);
}

static int cam_register(struct cam *cam)
{
	struct device *dev = cam->dev;
	int ret;

	cam->mdev.dev = dev;
	/* The name libcamera knows for the raw cameras of these chips */
	strscpy(cam->mdev.driver_name, "mtk-seninf");
	strscpy(cam->mdev.model, "TB375FC cameras");
	media_device_init(&cam->mdev);
	cam->v4l2.mdev = &cam->mdev;
	ret = v4l2_device_register(dev, &cam->v4l2);
	if (ret)
		goto media;

	ret = camera_register(cam, REAR);
	if (ret)
		goto v4l2;
	ret = camera_register(cam, FRONT);
	if (ret)
		goto rear;
	ret = v4l2_device_register_subdev_nodes(&cam->v4l2);
	if (!ret)
		ret = media_device_register(&cam->mdev);
	if (!ret)
		return 0;
	camera_unregister(&cam->cameras[FRONT]);
rear:
	camera_unregister(&cam->cameras[REAR]);
v4l2:
	v4l2_device_unregister(&cam->v4l2);
media:
	media_device_cleanup(&cam->mdev);
	return dev_err_probe(dev, ret, "video devices\n");
}

/*
 * The camera domains lose their state asleep, with writes in flight. They are
 * also powered on early in every resume, used or not, and off again some time
 * after it. Both write to gates behind the "cam" clock, and with its mux closed
 * that is a bus error and a panic. So the clock is held open from here until
 * the domains are off again, see cam_pm_notify().
 */
static int cam_suspend(struct device *dev)
{
	struct cam *cam = dev_get_drvdata(dev);
	int ret;

	if (cam->active || cam->stuck)
		return -EBUSY;
	ret = clock_vote(cam);
	if (!ret)
		cam->slept = true;
	return ret;
}

static DEFINE_SIMPLE_DEV_PM_OPS(cam_pm_ops, cam_suspend, NULL);

static int cam_pm_notify(struct notifier_block *nb, unsigned long event, void *data)
{
	struct cam *cam = container_of(nb, struct cam, pm_nb);
	int i, up, ret = 0;

	if (event != PM_POST_SUSPEND || !cam->slept)
		return NOTIFY_DONE;
	cam->slept = false;
	/* The last put powers a domain off at once, not from a work */
	for (up = 0; up < cam->pds->num_pds; up++) {
		ret = pm_runtime_resume_and_get(cam->pds->pd_devs[up]);
		if (ret < 0)
			break;
	}
	for (i = up - 1; i >= 0; i--)
		pm_runtime_put_sync_suspend(cam->pds->pd_devs[i]);
	if (ret < 0)	/* keep the vote: some domain may still be on */
		dev_err(cam->dev, "domains after the resume: %d\n", ret);
	else
		clock_unvote(cam);
	return NOTIFY_OK;
}

static void cam_pm_unregister(void *data)
{
	unregister_pm_notifier(data);
}

static int cam_probe(struct platform_device *pdev)
{
	static const char * const pd_names[] = { "mm-infra", "cam-main", "csi-rx" };
	const struct dev_pm_domain_attach_data pd_data = {
		.pd_names = pd_names,
		.num_pd_names = ARRAY_SIZE(pd_names),
		.pd_flags = PD_FLAG_NO_DEV_LINK,
	};
	struct device *dev = &pdev->dev;
	struct nvmem_device *fuses;
	struct cam *cam;
	int i, ret;

	cam = devm_kzalloc(dev, sizeof(*cam), GFP_KERNEL);
	if (!cam)
		return -ENOMEM;
	cam->dev = dev;
	mutex_init(&cam->lock);
	spin_lock_init(&cam->slock);
	INIT_WORK(&cam->af_work, af_work);
	INIT_WORK(&cam->start_work, start_work);
	cam->af_last = AF_DEFAULT;
	platform_set_drvdata(pdev, cam);

#define MAP(field, name) do {							\
	cam->field = devm_platform_ioremap_resource_byname(pdev, name);		\
	if (IS_ERR(cam->field))							\
		return dev_err_probe(dev, PTR_ERR(cam->field), "%s\n", name);	\
} while (0)
#define GET(field, call) do {							\
	cam->field = call;							\
	if (IS_ERR(cam->field))							\
		return dev_err_probe(dev, PTR_ERR(cam->field), #field "\n");	\
} while (0)
	MAP(ana, "ana-rx");
	MAP(seninf, "seninf");
	MAP(larb, "larb14");
	MAP(sv, "sv");
	MAP(dma, "sv-dma");
	MAP(cq, "sv-cq");
	MAP(sv_in, "sv-inner");
	MAP(dma_in, "sv-inner-dma");
	GET(analog, devm_gpiod_get(dev, "analog-enable", GPIOD_OUT_LOW));
	GET(dovdd, devm_regulator_get(dev, "dovdd"));
	GET(afvdd, devm_regulator_get(dev, "afvdd"));
	GET(pins, devm_pinctrl_get(dev));
	GET(hwv, syscon_regmap_lookup_by_compatible("mediatek,mt6897-hwv"));
	GET(topckgen, syscon_regmap_lookup_by_compatible("mediatek,mt6897-topckgen"));
	for (i = 0; i < ARRAY_SIZE(sensors); i++) {
		GET(reset[i], devm_gpiod_get_index(dev, "reset", i, GPIOD_OUT_HIGH));
		GET(core[i], devm_gpiod_get_index(dev, "core-enable", i, GPIOD_OUT_LOW));
		GET(mclk_on[i], pinctrl_lookup_state(cam->pins,
						     i ? "front-active" : "rear-active"));
		GET(mclk_off[i], pinctrl_lookup_state(cam->pins,
						      i ? "front-idle" : "rear-idle"));
		/* Neither clock pin has to run between captures */
		ret = pinctrl_select_state(cam->pins, cam->mclk_off[i]);
		if (ret)
			return ret;
	}

	cam->num_clks = devm_clk_bulk_get_all(dev, &cam->clks);
	if (cam->num_clks < 3)
		return dev_err_probe(dev, cam->num_clks < 0 ? cam->num_clks : -EINVAL,
				     "clocks\n");
	if (clk_get_rate(cam->clks[REAR].clk) != 24000000 ||
	    clk_get_rate(cam->clks[FRONT].clk) != 24000000 ||
	    regulator_get_voltage(cam->dovdd) != 1800000 ||
	    regulator_get_voltage(cam->afvdd) != 2800000)
		return dev_err_probe(dev, -ERANGE, "unexpected sensor clock or supply\n");

	for (i = 0; i < ARRAY_SIZE(sensors); i++) {
		struct device_node *bus = of_parse_phandle(dev->of_node, "i2c-bus", i);

		cam->i2c[i] = bus ? of_get_i2c_adapter_by_node(bus) : NULL;
		of_node_put(bus);
		if (!cam->i2c[i])
			return -EPROBE_DEFER;
		ret = devm_add_action_or_reset(dev, cam_put_i2c, cam->i2c[i]);
		if (ret)
			return ret;
	}
	ret = devm_pm_domain_attach_list(dev, &pd_data, &cam->pds);
	if (ret != ARRAY_SIZE(pd_names))
		return dev_err_probe(dev, ret < 0 ? ret : -ENODEV, "power domains\n");

	ret = cam_get_device(cam, "/soc/video-codec@16000000", &cam->codec);
	for (i = 0; !ret && i < ARRAY_SIZE(path_nodes); i++)
		ret = cam_get_device(cam, path_nodes[i], &cam->path[i]);
	if (ret)
		return ret;

	/* Physically contiguous and below 4 GiB, see the top of the file */
	if (iommu_get_domain_for_dev(dev))
		return dev_err_probe(dev, -EINVAL, "unexpected IOMMU\n");
	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32));
	if (ret)
		return ret;

	fuses = nvmem_device_find("mtk-devinfo", device_match_name);
	if (IS_ERR(fuses))
		return dev_err_probe(dev, PTR_ERR(fuses), "eFuses\n");
	ret = nvmem_device_read(fuses, 0x1d4, sizeof(cam->trim), cam->trim);
	nvmem_device_put(fuses);
	if (ret != sizeof(cam->trim))
		return dev_err_probe(dev, ret < 0 ? ret : -EIO, "eFuses\n");

	for (i = 0; i < ARRAY_SIZE(cam->irq); i++) {
		cam->irq[i] = platform_get_irq(pdev, i);
		if (cam->irq[i] < 0)
			return cam->irq[i];
		ret = devm_request_irq(dev, cam->irq[i], cam_irq, IRQF_NO_AUTOEN,
				       dev_name(dev), cam);
		if (ret)
			return ret;
	}

	mutex_init(&cam->vote_lock);
	cam->pm_nb.notifier_call = cam_pm_notify;
	ret = register_pm_notifier(&cam->pm_nb);
	if (ret)
		return ret;
	ret = devm_add_action_or_reset(dev, cam_pm_unregister, &cam->pm_nb);
	if (ret)
		return ret;
	return cam_register(cam);
}

static void cam_remove(struct platform_device *pdev)
{
	struct cam *cam = platform_get_drvdata(pdev);

	media_device_unregister(&cam->mdev);
	camera_unregister(&cam->cameras[FRONT]);
	camera_unregister(&cam->cameras[REAR]);
	v4l2_device_unregister(&cam->v4l2);
	media_device_cleanup(&cam->mdev);
}

static const struct of_device_id cam_match[] = {
	{ .compatible = "lenovo,tb375fc-camera" },
	{ }
};

static struct platform_driver cam_driver = {
	.probe = cam_probe,
	.remove = cam_remove,
	.driver = {
		.name = "tb375fc-camera",
		.of_match_table = cam_match,
		.pm = pm_sleep_ptr(&cam_pm_ops),
		.suppress_bind_attrs = true,
	},
};

static int overlay_id;

static int __init cam_init(void)
{
	int ret;

	if (!of_machine_is_compatible("lenovo,tb375fc"))
		return -ENODEV;
	ret = of_overlay_fdt_apply(capture_dtbo, capture_dtbo_len, &overlay_id, NULL);
	if (!ret)
		ret = platform_driver_register(&cam_driver);
	if (ret && overlay_id > 0)
		of_overlay_remove(&overlay_id);
	return ret;
}

static void __exit cam_exit(void)
{
	platform_driver_unregister(&cam_driver);
	of_overlay_remove(&overlay_id);
}

module_init(cam_init);
module_exit(cam_exit);
MODULE_FIRMWARE("lenovo/tb375fc/ov13b10-video.bin");
MODULE_FIRMWARE("lenovo/tb375fc/sc820cs-video.bin");
/* It enables the path to memory, and is the user of the page table */
MODULE_SOFTDEP("pre: mt6897-vdec");
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("TB375FC rear and front cameras");
