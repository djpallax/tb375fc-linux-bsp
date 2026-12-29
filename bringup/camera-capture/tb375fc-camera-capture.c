// SPDX-License-Identifier: GPL-2.0-only
/*
 * One-shot RAW10 capture from the rear OV13B10 of the TB375FC:
 * CSI1 -> SENINF 2 -> mux 0 -> CAMSV0 -> a physically contiguous buffer.
 *
 * The writes go through the MDP IOMMU even with MMU_EN clear in the LARB port.
 * The buffer is mapped there for the length of a capture, at an IOVA equal to
 * its physical address: both routes then end in the buffer. The page table is
 * the one of the video decoder. The capture engine starts only after its
 * working registers read back the buffer address, and it gets a single buffer:
 * with none left it drops the next frames.
 *
 * Usage: echo 1 > /sys/kernel/debug/tb375fc-camera/capture
 *        cat /sys/kernel/debug/tb375fc-camera/frame > frame.raw
 */
#include <linux/bitfield.h>
#include <linux/clk.h>
#include <linux/debugfs.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/firmware.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/io.h>
#include <linux/iommu.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/pinctrl/consumer.h>
#include <linux/platform_device.h>
#include <linux/pm_domain.h>
#include <linux/pm_runtime.h>
#include <linux/regulator/consumer.h>

#include "capture-data.h"

#define WIDTH		4208
#define HEIGHT		3120
#define STRIDE		ALIGN(WIDTH * 10 / 8, 16)
#define FRAME_SIZE	(STRIDE * HEIGHT)
/* Untouched pages around the frame show a write outside of it */
#define GUARD		SZ_64K
#define FILL		0xa5
#define DT_RAW10	0x2b

/* SENINF, relative to its base. CSI1 is interface 2 */
#define SENINF_INTF		2
#define SENINF_TOP_CTRL2	0x04
#define SENINF_TOP_MUX_CTRL_0	0x10
#define SENINF_CTRL		(0x200 + 0x1000 * SENINF_INTF)
#define SENINF_CSI2_CTRL	(SENINF_CTRL + 0x10)
#define SENINF_CSI2_S(n)	(0xa00 + 0x1000 * SENINF_INTF + 0x20 + 4 * (n))
#define SENINF_CSI2_CH(n)	(0xa00 + 0x1000 * SENINF_INTF + 0x60 + 4 * (n))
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

#define CSIRX_TOP_CTRL		0xc000
#define CSIRX_TOP_SW_RESET	BIT(0)
#define CSIRX_8PIX_SHARE	BIT(16)
#define CSIRX_BG_CORE		BIT(0)
#define CSIRX_BG_LPF		BIT(1)
#define CSIRX_CAL_EN		GENMASK(21, 16)

#define OV_ADDR			0x36
#define OV_CHIP_ID		0x300a
#define OV_MODE_SELECT		0x0100
#define OV_SW_RESET		0x0103
#define OV_EXPOSURE		0x3500
#define OV_ANALOG_GAIN		0x3508
#define OV_OUTPUT_SIZE		0x3808
#define OV_TABLE		"lenovo/tb375fc/ov13b10-video.bin"

static uint tag = 2;
module_param(tag, uint, 0600);
MODULE_PARM_DESC(tag, "CAMSV0 slot, 0-7. Android uses 2");
static uint pix_mode = 3;
module_param(pix_mode, uint, 0600);
MODULE_PARM_DESC(pix_mode, "log2 of the pixels sent per clock; the capture engine takes 8, so 3");
static uint csi1_trim;
module_param(csi1_trim, uint, 0600);
MODULE_PARM_DESC(csi1_trim, "CSI1 termination word, eFuse offset 0x1d8");
static uint exposure;
module_param(exposure, uint, 0600);
MODULE_PARM_DESC(exposure, "Exposure in lines, 0 keeps the mode table");
static uint gain;
module_param(gain, uint, 0600);
MODULE_PARM_DESC(gain, "Analog gain register, 0 keeps the mode table");
static uint skip = 3;
module_param(skip, uint, 0600);
MODULE_PARM_DESC(skip, "Frames to let pass before the capture, up to 30");
static bool arm_only;
module_param(arm_only, bool, 0600);
MODULE_PARM_DESC(arm_only, "Program and check everything, start neither sensor nor DMA");

struct cam {
	struct device *dev;
	void __iomem *ana, *seninf, *larb, *sv, *dma, *cq, *sv_in, *dma_in;
	struct clk_bulk_data *clks;	/* clks[0] is the sensor's */
	int num_clks;
	struct dev_pm_domain_list *pds;
	struct i2c_adapter *i2c;
	struct gpio_desc *reset, *analog, *core;
	struct regulator *dovdd, *afvdd;
	struct pinctrl *pins;
	struct pinctrl_state *mclk_on, *mclk_off;
	struct mutex lock;		/* one capture at a time */
	void *cpu;
	dma_addr_t bus;
	struct device *iommu, *codec;	/* the IOMMU, and a user of its table */
	struct debugfs_blob_wrapper blob;
	struct dentry *dir;
};

static void rmw(void __iomem *reg, u32 mask, u32 val)
{
	writel((readl(reg) & ~mask) | val, reg);
}

/* ---- sensor ---- */

static int ov_write(struct cam *cam, u16 reg, u8 val)
{
	u8 buf[] = { reg >> 8, reg, val };
	struct i2c_msg msg = { .addr = OV_ADDR, .len = sizeof(buf), .buf = buf };
	int ret = i2c_transfer(cam->i2c, &msg, 1);

	return ret == 1 ? 0 : ret < 0 ? ret : -EIO;
}

static int ov_read(struct cam *cam, u16 reg, unsigned int len, u32 *val)
{
	u8 idx[] = { reg >> 8, reg }, buf[4];
	struct i2c_msg msg[] = {
		{ .addr = OV_ADDR, .len = sizeof(idx), .buf = idx },
		{ .addr = OV_ADDR, .flags = I2C_M_RD, .len = len, .buf = buf },
	};
	int ret = i2c_transfer(cam->i2c, msg, ARRAY_SIZE(msg));

	if (ret != ARRAY_SIZE(msg))
		return ret < 0 ? ret : -EIO;
	for (*val = 0, ret = 0; ret < len; ret++)
		*val = *val << 8 | buf[ret];
	return 0;
}

static void sensor_off(struct cam *cam)
{
	gpiod_set_value_cansleep(cam->reset, 1);
	regulator_disable(cam->afvdd);
	gpiod_set_value_cansleep(cam->core, 0);
	gpiod_set_value_cansleep(cam->analog, 0);
	regulator_disable(cam->dovdd);
	pinctrl_select_state(cam->pins, cam->mclk_off);
	clk_disable_unprepare(cam->clks[0].clk);
}

static int sensor_on(struct cam *cam)
{
	int ret;

	ret = clk_prepare_enable(cam->clks[0].clk);
	if (ret)
		return ret;
	ret = pinctrl_select_state(cam->pins, cam->mclk_on);
	if (ret)
		goto clock;
	usleep_range(1000, 2000);
	ret = regulator_enable(cam->dovdd);
	if (ret)
		goto pin;
	usleep_range(1000, 2000);
	gpiod_set_value_cansleep(cam->analog, 1);
	usleep_range(1000, 2000);
	gpiod_set_value_cansleep(cam->core, 1);
	usleep_range(5000, 6000);
	ret = regulator_enable(cam->afvdd);
	if (ret)
		goto rails;
	usleep_range(3000, 4000);
	gpiod_set_value_cansleep(cam->reset, 0);
	usleep_range(5000, 6000);
	return 0;

rails:
	gpiod_set_value_cansleep(cam->core, 0);
	gpiod_set_value_cansleep(cam->analog, 0);
	regulator_disable(cam->dovdd);
pin:
	pinctrl_select_state(cam->pins, cam->mclk_off);
clock:
	clk_disable_unprepare(cam->clks[0].clk);
	return ret;
}

static int sensor_setup(struct cam *cam)
{
	const struct firmware *fw;
	u32 id, size;
	size_t i;
	int ret;

	ret = ov_read(cam, OV_CHIP_ID, 3, &id);
	if (ret || id != 0x560d42)
		return dev_err_probe(cam->dev, ret ?: -ENODEV, "sensor ID %#x\n", id);

	ret = request_firmware(&fw, OV_TABLE, cam->dev);
	if (ret)
		return ret;
	if (!fw->size || fw->size % 3 || fw->size > SZ_4K)
		ret = -EINVAL;
	for (i = 0; !ret && i < fw->size; i += 3) {
		u16 reg = fw->data[i] << 8 | fw->data[i + 1];

		ret = reg == OV_MODE_SELECT ? -EINVAL :
					      ov_write(cam, reg, fw->data[i + 2]);
		if (reg == OV_SW_RESET)
			usleep_range(5000, 6000);
	}
	release_firmware(fw);
	if (ret)
		return ret;

	ret = ov_read(cam, OV_OUTPUT_SIZE, 4, &size);
	if (ret)
		return ret;
	if (size != (WIDTH << 16 | HEIGHT))
		return dev_err_probe(cam->dev, -EINVAL, "sensor size %#x\n", size);

	if (exposure)
		ret = ov_write(cam, OV_EXPOSURE, exposure >> 16) ?:
		      ov_write(cam, OV_EXPOSURE + 1, exposure >> 8) ?:
		      ov_write(cam, OV_EXPOSURE + 2, exposure);
	if (!ret && gain)
		ret = ov_write(cam, OV_ANALOG_GAIN, gain >> 8) ?:
		      ov_write(cam, OV_ANALOG_GAIN + 1, gain);
	return ret;
}

/* ---- receiver: the values that delivered packets with a correct CRC ---- */

static void csi1_start(struct cam *cam)
{
	const u32 analog = BIT(20) | GENMASK(14, 12) | GENMASK(10, 8) | GENMASK(1, 0);
	const u32 eq = GENMASK(15, 8) | GENMASK(6, 0);
	const u32 timing = GENMASK(25, 8) | BIT(29);
	const u32 lane = 40 << 18 | 64 << 8 | BIT(29);
	const struct { u32 off, mask, val; } cfg[] = {
		{ 0xc040, GENMASK(9, 8) | GENMASK(1, 0), BIT(0) },
		{ 0x8000, analog, BIT(14) | GENMASK(10, 8) },
		{ 0x9000, analog, GENMASK(10, 8) },
		{ 0x8014, eq, 0x177 },
		{ 0x9014, eq, 0x177 },
		{ 0x80f4, U32_MAX, 0x04340244 },
		{ 0x8100, BIT(8) | BIT(0), BIT(8) | BIT(0) },
		{ 0x9100, BIT(8) | BIT(0), BIT(8) | BIT(0) },
		{ 0x8020, CSIRX_CAL_EN, 0 },
		{ 0x9020, CSIRX_CAL_EN, 0 },
		{ 0xa004, BIT(31) | 0x777777, BIT(31) | 0x403102 },
		{ 0xa010, GENMASK(23, 16), 40 << 16 },
		{ 0xa020, timing, lane },
		{ 0xa024, timing, lane },
		{ 0xa028, timing, lane },
		{ 0xa02c, timing, lane },
		{ 0xa0f0, U32_MAX, 0xf1 },
		{ 0xa180, BIT(3), BIT(3) },
		{ 0xa000, GENMASK(11, 8) | GENMASK(1, 0), GENMASK(11, 8) | BIT(0) },
		{ 0xd004, GENMASK(9, 7) | GENMASK(5, 4) | GENMASK(2, 0),
			  BIT(7) | GENMASK(5, 4) | GENMASK(2, 1) },
		{ 0xd008, GENMASK(10, 0), 0 },
		{ 0xd010, GENMASK(31, 11) | GENMASK(9, 8) | GENMASK(4, 0), BIT(8) | 31 },
		{ 0xd000, GENMASK(3, 0), GENMASK(3, 0) },
		{ 0xd0e0, BIT(17), BIT(17) },
	};
	void __iomem *ana = cam->ana;
	unsigned int i;

	rmw(ana + CSIRX_TOP_CTRL, 0, CSIRX_TOP_SW_RESET);
	readl(ana + CSIRX_TOP_CTRL);
	udelay(1);
	rmw(ana + CSIRX_TOP_CTRL, CSIRX_TOP_SW_RESET | CSIRX_8PIX_SHARE, 0);

	for (i = 0; i < ARRAY_SIZE(cfg); i++)
		rmw(ana + cfg[i].off, cfg[i].mask, cfg[i].val);
	for (i = 0; csi1_trim && i < 6; i++) {
		u32 code = csi1_trim >> (27 - i * 5) & 0x1f;

		rmw(ana + 0x8008 + i / 3 * 0x1000 + i % 3 * 4,
		    GENMASK(12, 8) | GENMASK(4, 0), code << 8 | code);
	}
	udelay(200);
	for (i = 0; i < 2; i++) {
		void __iomem *bank = ana + 0x8000 + i * 0x1000;

		rmw(bank, 0, CSIRX_BG_CORE);
		readl(bank);
		udelay(30);
		rmw(bank, 0, CSIRX_BG_LPF);
		readl(bank);
		udelay(1);
		rmw(bank + 0x20, 0, CSIRX_CAL_EN);
	}
	writel(U32_MAX, ana + 0xd0c8);
}

static void csi1_stop(struct cam *cam)
{
	writel(0, cam->ana + 0xd000);
	rmw(cam->ana + 0x8020, CSIRX_CAL_EN, 0);
	rmw(cam->ana + 0x9020, CSIRX_CAL_EN, 0);
	rmw(cam->ana + 0x8000, CSIRX_BG_CORE | CSIRX_BG_LPF, 0);
	rmw(cam->ana + 0x9000, CSIRX_BG_CORE | CSIRX_BG_LPF, 0);
	readl(cam->ana + 0x9000);
}

/* ---- SENINF: interface 2 -> mux 0 -> the CAMSV0 slot ---- */

static void seninf_start(struct cam *cam)
{
	void __iomem *base = cam->seninf;
	void __iomem *mux = base + CAM_MUX(tag);
	unsigned int shift = tag % 4 * 8;
	int i, page;

	for (i = 0; i < CAM_MUX_NUM; i++)
		rmw(base + CAM_MUX(i) + PCSR_CTRL, PCSR_EN, 0);

	for (i = 0; i < 8; i++)
		writel(0, base + SENINF_CSI2_S(i));
	for (i = 0; i < 4; i++)
		writel(0, base + SENINF_CSI2_CH(i));
	/* Virtual channel 0, RAW10, both interleaved, into group 0 */
	writel(DT_RAW10 << 16 | BIT(4) | BIT(0), base + SENINF_CSI2_S(0));
	writel(BIT(8), base + SENINF_CSI2_CH(0));

	rmw(base + SENINF_TOP_CTRL2, 0, BIT(1));
	rmw(base + SENINF_CSI2_CTRL, 0, BIT(0));
	rmw(base + SENINF_CTRL, 0, BIT(0));

	rmw(base + MUX_CTRL_0, 0, BIT(0));
	rmw(base + MUX_CTRL_1, GENMASK(10, 8) | GENMASK(3, 0),
	    pix_mode << 8 | MUX_SRC_MIPI);
	rmw(base + MUX_OPT, BIT(17) | BIT(16), BIT(3));
	rmw(base + MUX_CTRL_0, 0, BIT(2) | BIT(1));
	rmw(base + MUX_CTRL_0, BIT(2) | BIT(1), 0);
	rmw(base + SENINF_TOP_MUX_CTRL_0, GENMASK(4, 0), SENINF_INTF);
	rmw(base + MUX_VC_SEL0, GENMASK(7, 0), BIT(7));

	/* The slot has a next and a current page; fill in both */
	for (page = 1; page >= 0; page--) {
		rmw(base + GCSR_DYN_CTRL, GCSR_PAGE_SEL, page ? GCSR_PAGE_SEL : 0);
		rmw(mux + PCSR_OPT, GENMASK(26, 24) | GENMASK(15, 0),
		    (tag / 4) << 24 | BIT(15) | DT_RAW10 << 8 | BIT(7));
		rmw(mux + PCSR_TAG_VC_SEL, 0xff << shift, BIT(7) << shift);
		rmw(mux + PCSR_TAG_DT_SEL, 0xff << shift,
		    (BIT(7) | DT_RAW10) << shift);
		writel(HEIGHT << 16 | WIDTH, mux + PCSR_CHK_CTL);
		/* Source 0 is the first output of mux 0, now and next */
		rmw(mux + PCSR_CTRL, GENMASK(22, 16) | GENMASK(10, 0),
		    pix_mode << 8 | PCSR_EN);
	}
	writel(BIT(8) | BIT(1) | BIT(0), mux + PCSR_IRQ_STATUS);
}

static void seninf_stop(struct cam *cam)
{
	void __iomem *base = cam->seninf;

	rmw(base + CAM_MUX(tag) + PCSR_CTRL, PCSR_EN, 0);
	rmw(base + MUX_CTRL_0, BIT(0), 0);
	rmw(base + SENINF_CTRL, BIT(0), 0);
	rmw(base + SENINF_CSI2_CTRL, BIT(0), 0);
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
	u32 lo = readl(cam->dma_in + DMA_ADDR(tag));
	u32 hi = readl(cam->dma_in + DMA_ADDR_MSB(tag));
	u32 basic = readl(cam->dma_in + DMA_BASIC(tag));
	u32 pxl = readl(cam->sv_in + SV_GRAB_PXL(tag));
	u32 lin = readl(cam->sv_in + SV_GRAB_LIN(tag));
	u32 fmt = readl(cam->sv_in + SV_FORMAT(tag));

	dev_info(cam->dev, "loaded: addr=%#x:%08x basic=%#x pxl=%#x lin=%#x fmt=%#x\n",
		 hi, lo, basic, pxl, lin, fmt);
	return lo == addr && !hi && FIELD_GET(DMA_STRIDE, basic) == STRIDE &&
	       pxl == WIDTH << 16 && lin == HEIGHT << 16 &&
	       (fmt & SV_FORMAT_USED) == SV_FORMAT_RAW10;
}

static int sv_setup(struct cam *cam)
{
	u32 addr = lower_32_bits(cam->bus + GUARD);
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
	dev_info(cam->dev, "idle: dma_en=%#x sen=%#x vf=%#x path=%#x db=%#x dcif=%#x/%#x basic=%#x\n",
		 readl(sv + SV_DMA_EN_IMG), readl(sv + SV_SEN_MODE),
		 readl(sv + SV_VF_CON), readl(sv + SV_PATH_CFG),
		 readl(sv + SV_MODULE_DB), readl(sv + SV_DCIF_SET),
		 readl(sv + SV_DCIF_SEL), readl(dma + DMA_BASIC(tag)));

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
	writel(BIT(tag), sv + SV_GROUP_TAG(0));
	writel(BIT(tag), sv + SV_FIRST_TAG);
	writel(BIT(tag), sv + SV_LAST_TAG);
	writel(BIT(16) | BIT(0), sv + SV_DONE_EN);
	writel(GENMASK(2, 0) << (8 + tag * 3) | GENMASK(1, 0), sv + SV_ERR_EN);
	writel(BIT(2 + tag * 4), sv + SV_SOF_EN);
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

	writel(WIDTH << 16, sv + SV_GRAB_PXL(tag));
	writel(HEIGHT << 16, sv + SV_GRAB_LIN(tag));
	writel(SV_FORMAT_RAW10, sv + SV_FORMAT(tag));
	rmw(dma + DMA_BASIC(tag), DMA_STRIDE, FIELD_PREP(DMA_STRIDE, STRIDE));
	writel(BIT(tag), sv + SV_DMA_EN_IMG);
	writel(SV_FBC_EN, sv + SV_FBC0(tag));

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

static void sv_stop(struct cam *cam)
{
	void __iomem *sv = cam->sv;
	int i;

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
	sv_reset(cam);
	writel(0, sv + SV_DMA_EN_IMG);
	writel(0, sv + SV_FBC0(tag));
	sv_load(cam);
}

static void show_state(struct cam *cam, const char *when)
{
	void __iomem *mux = cam->seninf + CAM_MUX(tag);

	dev_info(cam->dev, "%s: csi packets=%#x irq=%#x, mux=%#x irq=%#x, slot ctrl=%#x opt=%#x size=%#x irq=%#x\n",
		 when, readl(cam->ana + 0xd0dc), readl(cam->ana + 0xd0c8),
		 readl(cam->seninf + MUX_CTRL_1), readl(cam->seninf + SENINF_MUX + 0x14),
		 readl(mux + PCSR_CTRL), readl(mux + PCSR_OPT),
		 readl(mux + PCSR_CHK_RES), readl(mux + PCSR_IRQ_STATUS));
	dev_info(cam->dev, "%s: sv sen=%#x vf=%#x vf_st=%#x size=%#x fbc=%#x/%#x dma_en=%#x db=%#x\n",
		 when, readl(cam->sv + SV_SEN_MODE), readl(cam->sv + SV_VF_CON),
		 readl(cam->sv + SV_VF_ST(tag)), readl(cam->sv + SV_FRMSIZE_ST),
		 readl(cam->sv + SV_FBC0(tag)), readl(cam->sv + SV_FBC1(tag)),
		 readl(cam->sv + SV_DMA_EN_IMG), readl(cam->sv + SV_MODULE_DB));
}

/* Returns 0 once a frame is complete. The status bits may clear on read */
static int wait_frame(struct cam *cam)
{
	unsigned long end = jiffies + msecs_to_jiffies(1500);
	u32 done = 0, err = 0, sof = 0, fbc;

	do {
		usleep_range(1000, 2000);
		sof |= readl(cam->sv + SV_SOF);
		err |= readl(cam->sv + SV_ERR);
		done |= readl(cam->sv + SV_DONE);
		fbc = readl(cam->sv + SV_FBC1(tag));
	} while (!(done & (BIT(16) | BIT(0))) && !(fbc & SV_FBC_WCNT) &&
		 time_before(jiffies, end));

	dev_info(cam->dev, "sof=%#x done=%#x err=%#x fbc=%#x\n", sof, done, err, fbc);
	show_state(cam, "end");
	return done & (BIT(16) | BIT(0)) || fbc & SV_FBC_WCNT ? 0 : -ETIMEDOUT;
}

static void check_buffer(struct cam *cam)
{
	u8 *buf = cam->cpu, *frame = buf + GUARD;
	u32 rows = 0, y;

	for (y = 0; y < HEIGHT; y++)
		rows += !!memchr_inv(frame + y * STRIDE, FILL, WIDTH * 10 / 8);
	dev_info(cam->dev, "rows written %u of %u, guards %s\n", rows, HEIGHT,
		 memchr_inv(buf, FILL, GUARD) ||
		 memchr_inv(frame + FRAME_SIZE, FILL, GUARD) ? "TOUCHED" : "intact");
}

static int stream(struct cam *cam)
{
	int ret, err;

	ret = sensor_on(cam);
	if (ret)
		return ret;
	ret = sensor_setup(cam);
	if (ret)
		goto off;
	ret = ov_write(cam, OV_MODE_SELECT, 1);
	if (ret)
		goto off;
	/* 95 ms holds a frame at 10 fps or more; the mode runs at 30 */
	msleep(min(skip, 30U) * 34 + 1);
	show_state(cam, "streaming");

	rmw(cam->sv + SV_SEN_MODE, 0, SV_CMOS_EN);
	rmw(cam->sv + SV_VF_CON, 0, SV_VFDATA_EN);
	rmw(cam->sv + SV_FBC0(tag), 0, SV_FBC_RCNT_INC);
	ret = wait_frame(cam);

	err = ov_write(cam, OV_MODE_SELECT, 0);
	if (err)
		dev_err(cam->dev, "sensor standby: %d\n", err);
	/* Let the frame in flight end before the receiver goes away */
	msleep(50);
off:
	sensor_off(cam);
	return ret;
}

#define MAP_SIZE	PAGE_ALIGN(FRAME_SIZE + 2 * GUARD)

static int map_buffer(struct cam *cam)
{
	struct iommu_domain *domain = iommu_get_domain_for_dev(cam->codec);
	size_t off;
	int ret;

	if (!domain || !(domain->type & __IOMMU_DOMAIN_PAGING))
		return dev_err_probe(cam->dev, -ENODEV, "no page table to map in\n");
	for (off = 0; off < MAP_SIZE; off += PAGE_SIZE)
		if (iommu_iova_to_phys(domain, cam->bus + off))
			return dev_err_probe(cam->dev, -EBUSY, "IOVA in use\n");

	/* Its resume loads the page table and flushes the TLB */
	ret = pm_runtime_resume_and_get(cam->iommu);
	if (ret < 0)
		return ret;
	ret = iommu_map(domain, cam->bus, cam->bus, MAP_SIZE,
			IOMMU_READ | IOMMU_WRITE, GFP_KERNEL);
	if (ret)
		pm_runtime_put(cam->iommu);
	return ret;
}

static void unmap_buffer(struct cam *cam)
{
	struct iommu_domain *domain = iommu_get_domain_for_dev(cam->codec);

	if (iommu_unmap(domain, cam->bus, MAP_SIZE) != MAP_SIZE)
		dev_err(cam->dev, "buffer not fully unmapped\n");
	pm_runtime_put(cam->iommu);
}

static int capture(struct cam *cam)
{
	int i, ret, up;

	if (tag >= SV_TAGS || pix_mode > 3)
		return -EINVAL;
	memset(cam->cpu, FILL, FRAME_SIZE + 2 * GUARD);
	wmb(); /* the pattern has to be in memory before the engine writes */

	for (up = 0; up < cam->pds->num_pds; up++) {
		ret = pm_runtime_resume_and_get(cam->pds->pd_devs[up]);
		if (ret < 0)
			goto domains;
	}
	ret = clk_bulk_prepare_enable(cam->num_clks - 1, cam->clks + 1);
	if (ret)
		goto domains;

	ret = map_buffer(cam);
	if (ret)
		goto clocks;

	/* The engine is checked first, before any pixel can reach it */
	ret = sv_setup(cam);
	if (!ret) {
		csi1_start(cam);
		seninf_start(cam);
		show_state(cam, "ready");
		if (!arm_only)
			ret = stream(cam);
	}
	sv_stop(cam);
	seninf_stop(cam);
	csi1_stop(cam);
	unmap_buffer(cam);
clocks:
	clk_bulk_disable_unprepare(cam->num_clks - 1, cam->clks + 1);
domains:
	for (i = up - 1; i >= 0; i--)
		pm_runtime_put_sync_suspend(cam->pds->pd_devs[i]);
	check_buffer(cam);
	dev_info(cam->dev, "capture: %d\n", ret);
	return ret;
}

static ssize_t capture_write(struct file *file, const char __user *ubuf,
			     size_t len, loff_t *pos)
{
	struct cam *cam = file->private_data;
	int ret;

	ret = mutex_lock_interruptible(&cam->lock);
	if (ret)
		return ret;
	ret = capture(cam);
	mutex_unlock(&cam->lock);
	return ret < 0 ? ret : len;
}

static const struct file_operations capture_fops = {
	.owner = THIS_MODULE,
	.open = simple_open,
	.write = capture_write,
};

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
		return dev_err_probe(cam->dev, -ENODEV, "%s\n", path);
	*out = &pdev->dev;
	return devm_add_action_or_reset(cam->dev, cam_put_device, *out);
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
	struct device_node *bus;
	struct cam *cam;
	int ret;

	cam = devm_kzalloc(dev, sizeof(*cam), GFP_KERNEL);
	if (!cam)
		return -ENOMEM;
	cam->dev = dev;
	mutex_init(&cam->lock);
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
	GET(reset, devm_gpiod_get(dev, "reset", GPIOD_OUT_HIGH));
	GET(analog, devm_gpiod_get(dev, "analog-enable", GPIOD_OUT_LOW));
	GET(core, devm_gpiod_get(dev, "core-enable", GPIOD_OUT_LOW));
	GET(dovdd, devm_regulator_get(dev, "dovdd"));
	GET(afvdd, devm_regulator_get(dev, "afvdd"));
	GET(pins, devm_pinctrl_get(dev));
	GET(mclk_on, pinctrl_lookup_state(cam->pins, "mclk-active"));
	GET(mclk_off, pinctrl_lookup_state(cam->pins, "mclk-idle"));

	cam->num_clks = devm_clk_bulk_get_all(dev, &cam->clks);
	if (cam->num_clks < 2)
		return dev_err_probe(dev, cam->num_clks < 0 ? cam->num_clks : -EINVAL,
				     "clocks\n");
	if (clk_get_rate(cam->clks[0].clk) != 24000000 ||
	    regulator_get_voltage(cam->dovdd) != 1800000 ||
	    regulator_get_voltage(cam->afvdd) != 2800000)
		return dev_err_probe(dev, -ERANGE, "unexpected sensor clock or supply\n");

	bus = of_parse_phandle(dev->of_node, "i2c-bus", 0);
	cam->i2c = bus ? of_get_i2c_adapter_by_node(bus) : NULL;
	of_node_put(bus);
	if (!cam->i2c)
		return -EPROBE_DEFER;
	ret = devm_add_action_or_reset(dev, cam_put_i2c, cam->i2c);
	if (ret)
		return ret;
	ret = devm_pm_domain_attach_list(dev, &pd_data, &cam->pds);
	if (ret != ARRAY_SIZE(pd_names))
		return dev_err_probe(dev, ret < 0 ? ret : -ENODEV, "power domains\n");

	ret = cam_get_device(cam, "/soc/iommu@1e810000", &cam->iommu);
	if (!ret)
		ret = cam_get_device(cam, "/soc/video-codec@16000000", &cam->codec);
	if (ret)
		return ret;

	/* Physically contiguous and below 4 GiB, see the top of the file */
	if (iommu_get_domain_for_dev(dev))
		return dev_err_probe(dev, -EINVAL, "unexpected IOMMU\n");
	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32));
	if (ret)
		return ret;
	cam->cpu = dmam_alloc_coherent(dev, FRAME_SIZE + 2 * GUARD, &cam->bus, GFP_KERNEL);
	if (!cam->cpu)
		return -ENOMEM;
	if (upper_32_bits(cam->bus + FRAME_SIZE + 2 * GUARD))
		return dev_err_probe(dev, -ERANGE, "buffer at %pad\n", &cam->bus);

	cam->blob.data = cam->cpu + GUARD;
	cam->blob.size = FRAME_SIZE;
	cam->dir = debugfs_create_dir("tb375fc-camera", NULL);
	debugfs_create_file("capture", 0200, cam->dir, cam, &capture_fops);
	debugfs_create_blob("frame", 0400, cam->dir, &cam->blob);
	dev_info(dev, "ready: %ux%u RAW10, stride %u, buffer %pad\n",
		 WIDTH, HEIGHT, STRIDE, &cam->bus);
	return 0;
}

static void cam_remove(struct platform_device *pdev)
{
	struct cam *cam = platform_get_drvdata(pdev);

	/* Waits for a capture in progress */
	debugfs_remove_recursive(cam->dir);
}

static const struct of_device_id cam_match[] = {
	{ .compatible = "lenovo,tb375fc-camera-capture" },
	{ }
};

/* No MODULE_DEVICE_TABLE: this test is loaded by hand */
static struct platform_driver cam_driver = {
	.probe = cam_probe,
	.remove = cam_remove,
	.driver = {
		.name = "tb375fc-camera-capture",
		.of_match_table = cam_match,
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
MODULE_FIRMWARE(OV_TABLE);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("TB375FC one-shot rear camera capture");
