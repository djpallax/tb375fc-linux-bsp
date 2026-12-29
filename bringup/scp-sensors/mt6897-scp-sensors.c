// SPDX-License-Identifier: GPL-2.0-only
/*
 * MT6897 sensor coprocessor (SCP): start, mailbox and the sensors behind it.
 *
 * The accelerometer, the gyroscope and the light sensor hang from buses that
 * belong to the SCP, a RISC-V core. The bootloader loads and verifies its
 * firmware and leaves the core in reset. The kernel releases it through the
 * secure monitor, tells it where the shared memory is and asks for samples.
 *
 * Messages live in fixed slots of a mailbox. A slot starts at an even word and
 * its pin is half of that; the slots to the coprocessor come first. Samples
 * come through a ring in shared memory, and a message says up to where it is
 * written.
 *
 * The sequence, the layouts and the numbers are those of the Lenovo TB375FC
 * kernel (drivers/misc/mediatek/scp/rv and sensor/2.0/sensorhub).
 */
#include <linux/arm-smccc.h>
#include <linux/build_bug.h>
#include <linux/clk.h>
#include <linux/completion.h>
#include <linux/debugfs.h>
#include <linux/iio/iio.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>
#include <linux/sched/clock.h>
#include <linux/seq_file.h>
#include <linux/sizes.h>
#include <linux/spinlock.h>
#include <linux/uaccess.h>
#include <linux/workqueue.h>
#include <linux/soc/mediatek/mtk_sip_svc.h>

#define SCP_CONTROL		MTK_SIP_SMC_CMD(0x528)
#define SCP_OP_RESET_RELEASE	3
#define SCP_OP_CLEAR_SPM	9
#define SCP_CLEAR_SPM_ARG	7
#define SCP_DVFS_CONTROL	MTK_SIP_SMC_CMD(0x232)
#define SCP_OP_RESOURCE		1

#define SCP_SRAM_SIZE		0x200000
#define SCP_TO_SPM		0x94	/* cfg */

#define SCP_CORE_WDT_IRQ	0x30
#define SCP_CORE_SHM_ADDR	0x44	/* zero until the core is released */
#define SCP_CORE_STATUS		0x70
#define SCP_CORE_PC		0x80
#define SCP_CORE_LR		0x84

/* The always-on register that keeps the coprocessor awake for a message */
#define SCP_AWAKE_SET		0x0
#define SCP_AWAKE_CLR		0x4
#define SCP_AWAKE_KEY		0xa0
#define SCP_AWAKE_LOCK		BIT(0)
#define SCP_AWAKE_UNLOCK	BIT(1)

#define SCP_MBOX_WORDS		64
#define SCP_MBOX_SET		0x100	/* to the coprocessor */
#define SCP_MBOX_CLR		0x10c	/* from the coprocessor */

#define SCP_READY_MS		3000
#define SCP_SEND_US		100000
#define SCP_AWAKE_US		1000000	/* right after its start it takes long */
#define SCP_ACK_MS		100
#define SCP_HUB_READY_MS	5000
#define SCP_IDLE_MS		5000

/* The slots of mailbox 1, after the tables of the stock device tree */
struct scp_slot {
	u8 pin, words;
};

static const struct scp_slot
	scp_tx_logger	= { 0, 6 },
	scp_tx_ctrl	= { 5, 16 },
	scp_tx_notify	= { 13, 7 },
	scp_rx_error	= { 17, 10 },
	scp_rx_logger	= { 22, 6 },
	scp_rx_ready	= { 25, 1 },
	scp_rx_ctrl	= { 26, 2 },
	scp_rx_notify	= { 27, 7 };

/* The log ring, the same as in the VCP */
#define SCP_LOG_MAGIC		0x504c5402
#define SCP_LOG_INFO_OFFSET	24
#define SCP_LOG_BUF_OFFSET	32
#define SCP_LOG_BUF_SIZE	SZ_1M
#define SCP_LOG_IPI_INIT	0x4c4f4701
#define SCP_LOG_IPI_ENABLE	0x4c4f4702
#define SCP_LOG_ON		0x101

/* The split of the shared memory, from scp-mem-tbl of the stock device tree */
#define SCP_SHM_SIZE		0x898000
#define SCP_SHM_LOG		0x692700
#define SCP_SHM_LOG_SIZE	0x180000

enum {
	HUB_SHM_DATA, HUB_SHM_SUPER, HUB_SHM_LIST, HUB_SHM_DEBUG,
	HUB_SHM_CUSTOM_W, HUB_SHM_CUSTOM_R, HUB_SHM_COUNT
};

static const struct {
	u32 offset, size, item;
} hub_shm_layout[HUB_SHM_COUNT] = {
	[HUB_SHM_DATA]		= { 0x592700, 0x100000, 36 },
	[HUB_SHM_SUPER]		= { 0x84f700, 0x10000, 76 },
	[HUB_SHM_LIST]		= { 0x85f700, 0x1000, 40 },
	[HUB_SHM_DEBUG]		= { 0x860700, 0x2000, 4040 },
	[HUB_SHM_CUSTOM_W]	= { 0x862700, 0x100, 64 },
	[HUB_SHM_CUSTOM_R]	= { 0x862800, 0x100, 64 },
};

/* Header of a ring. The positions are in bytes. */
#define HUB_RING_RP		0
#define HUB_RING_WP		4
#define HUB_RING_SIZE		8
#define HUB_RING_ITEM		12
#define HUB_RING_DATA		16

enum {
	HUB_CTRL_DISABLE	= 0,
	HUB_CTRL_ENABLE		= 1,
	HUB_CTRL_MASK_NOTIFY	= 8,
	HUB_CTRL_UNMASK_NOTIFY	= 9,
	HUB_CTRL_SHARE_MEMORY	= 11,
};

enum {
	HUB_NOTIFY_DATA		= 0,
	HUB_NOTIFY_FULL		= 1,
	HUB_NOTIFY_READY	= 4,
	HUB_NOTIFY_LIST		= 5,
};

#define HUB_CRC_LEN		4	/* the header up to the CRC */

struct hub_ctrl {
	u8 sequence, type, command, length;
	u8 crc, pad[3];
	u8 data[56];
};
static_assert(sizeof(struct hub_ctrl) == 64);

struct hub_ack {
	u8 sequence, type, command;
	s8 ret;
	u8 crc, pad[3];
};
static_assert(sizeof(struct hub_ack) == 8);

struct hub_notify {
	u8 sequence, type, command, length;
	u8 crc, pad[3];
	__le32 value[5];
};
static_assert(sizeof(struct hub_notify) == 28);

struct hub_batch {
	__le64 delay, latency;	/* ns */
};

/* The vendor's compiler packs the entries: they start at an odd address */
struct hub_shm_cmd {
	u8 count;
	struct {
		u8 payload;
		u8 pad[3];
		__le32 base;
	} __packed entry[4];
	u8 pad[3];
} __packed;
static_assert(sizeof(struct hub_shm_cmd) == 36);

struct hub_sample {
	u8 type, action, accuracy, pad;
	__le64 timestamp;
	__le32 value[6];
} __packed;
static_assert(sizeof(struct hub_sample) == 36);

struct hub_info {
	u8 type, pad[3];
	__le32 gain;
	char name[16], vendor[16];
};
static_assert(sizeof(struct hub_info) == 40);

/* Types and units are Android's: m/s^2, rad/s, lux, all times the gain */
#define HUB_TYPE_ACCEL		1
#define HUB_TYPE_GYRO		4
#define HUB_TYPE_LIGHT		5
#define HUB_ACTION_DATA		0

#define HUB_PERIOD_NS		20000000ULL

struct scp;

struct scp_sensor {
	struct scp *scp;
	struct mutex lock;	/* on, and the messages that change it */
	struct delayed_work idle;
	wait_queue_head_t wait;
	bool on, held;
	u8 type;
	u32 gain;
	char name[17];
	/* under scp->sample_lock */
	unsigned int count;
	s32 value[3];
	struct iio_mount_matrix orientation;
};

struct scp {
	struct device *dev;
	void __iomem *cfg, *core, *awake, *mbox, *shm;
	phys_addr_t shm_phys;
	struct clk *clk;

	struct mutex send_lock;		/* a slot being filled, and @up */
	bool up;
	struct completion ready;
	u32 ready_size;
	bool log_wanted, was_running;
	struct work_struct log_work;

	struct mutex hub_lock;		/* one control message at a time */
	u8 sequence;
	struct hub_ack ack;
	struct completion ack_done, hub_ready, list_done;
	u32 list_wp;

	spinlock_t sample_lock;
	struct scp_sensor *sensor[256];
	unsigned int samples, other_samples, bad_messages;
	u8 last_action, last_type;

	struct dentry *debugfs;
};

static u8 hub_crc8(const void *data)
{
	const u8 *p = data;
	u8 crc = 0;
	int i, bit;

	for (i = 0; i < HUB_CRC_LEN; i++) {
		crc ^= p[i];
		for (bit = 0; bit < 8; bit++)
			crc = crc & 1 ? (crc >> 1) ^ 0x8c : crc >> 1;
	}
	return crc;
}

static long scp_smc(struct scp *scp, u32 function, u32 op, u32 arg)
{
	struct arm_smccc_res res;

	arm_smccc_smc(function, op, arg, 0, 0, 0, 0, 0, &res);
	if (res.a0)
		dev_err_ratelimited(scp->dev, "secure call %#x(%u, %u) failed: %ld\n",
				    function, op, arg, (long)res.a0);
	return (long)res.a0;
}

/* The coprocessor clears the bit once it is awake, or may sleep again */
static int scp_awake(struct scp *scp, u32 request)
{
	u32 value;
	int ret;

	writel(SCP_AWAKE_KEY | request, scp->awake + SCP_AWAKE_SET);
	ret = readl_poll_timeout(scp->awake + SCP_AWAKE_SET, value, !(value & request),
				 10, SCP_AWAKE_US);
	writel(SCP_AWAKE_KEY | request, scp->awake + SCP_AWAKE_CLR);
	if (ret)
		dev_err_ratelimited(scp->dev, "wake request %#x not taken: %#x, pc %#x\n",
				    request, value, readl(scp->core + SCP_CORE_PC));
	return ret;
}

static int scp_send(struct scp *scp, struct scp_slot slot, const void *data, size_t len)
{
	u32 words[16] = {}, status;
	int ret;

	if (WARN_ON(len > slot.words * sizeof(u32)))
		return -EINVAL;
	memcpy(words, data, len);

	mutex_lock(&scp->send_lock);
	if (!scp->up) {
		ret = -EHOSTDOWN;
		goto unlock;
	}
	ret = scp_awake(scp, SCP_AWAKE_LOCK);
	if (ret)
		goto unlock;
	ret = readl_poll_timeout(scp->mbox + SCP_MBOX_SET, status,
				 !(status & BIT(slot.pin)), 20, SCP_SEND_US);
	if (!ret) {
		__iowrite32_copy(scp->mbox + slot.pin * 8, words, slot.words);
		/* The message has to be there before the pin goes up */
		wmb();
		writel(BIT(slot.pin), scp->mbox + SCP_MBOX_SET);
	}
	scp_awake(scp, SCP_AWAKE_UNLOCK);
unlock:
	mutex_unlock(&scp->send_lock);
	return ret;
}

/* The log: only a help for bring-up, nothing depends on it */

static void scp_log_work(struct work_struct *work)
{
	struct scp *scp = container_of(work, struct scp, log_work);
	void __iomem *log = scp->shm + SCP_SHM_LOG;
	u64 now = local_clock();
	u32 msg[6] = {};

	memset_io(log, 0, SCP_LOG_BUF_OFFSET);
	writel(SCP_LOG_MAGIC, log);
	writel(SCP_LOG_INFO_OFFSET, log + 4);
	writel(SCP_LOG_INFO_OFFSET, log + 12);
	writel(SCP_LOG_BUF_OFFSET, log + 16);
	writel(SCP_LOG_BUF_SIZE, log + 20);

	msg[0] = SCP_LOG_IPI_INIT;
	msg[1] = scp->shm_phys + SCP_SHM_LOG;
	msg[2] = SCP_SHM_LOG_SIZE;
	msg[3] = upper_32_bits(now);
	msg[4] = lower_32_bits(now);
	if (scp_send(scp, scp_tx_logger, msg, sizeof(msg)))
		return;
	usleep_range(2000, 3000);
	memset(msg, 0, sizeof(msg));
	msg[0] = SCP_LOG_IPI_ENABLE;
	msg[1] = SCP_LOG_ON;
	if (!scp_send(scp, scp_tx_logger, msg, sizeof(msg)))
		writel(1, log + 8);
}

/* Shared memory rings */

static void hub_ring_init(struct scp *scp, unsigned int id)
{
	void __iomem *ring = scp->shm + hub_shm_layout[id].offset;
	u32 item = hub_shm_layout[id].item;

	writel(0, ring + HUB_RING_RP);
	writel(0, ring + HUB_RING_WP);
	writel(rounddown(hub_shm_layout[id].size - HUB_RING_DATA, item), ring + HUB_RING_SIZE);
	writel(item, ring + HUB_RING_ITEM);
}

/* Take one item, if there is one before @wp. The kernel owns the read position. */
static bool hub_ring_read(struct scp *scp, unsigned int id, u32 wp, void *item)
{
	void __iomem *ring = scp->shm + hub_shm_layout[id].offset;
	u32 len = hub_shm_layout[id].item, rp = readl(ring + HUB_RING_RP);
	u32 size = rounddown(hub_shm_layout[id].size - HUB_RING_DATA, len);

	if (wp >= size || wp % len || rp >= size || rp % len) {
		dev_err_ratelimited(scp->dev, "ring %u: positions %#x %#x\n", id, rp, wp);
		writel(0, ring + HUB_RING_RP);
		return false;
	}
	if (rp == wp)
		return false;
	memcpy_fromio(item, ring + HUB_RING_DATA + rp, len);
	rp += len;
	writel(rp == size ? 0 : rp, ring + HUB_RING_RP);
	return true;
}

static void hub_take_samples(struct scp *scp, u32 wp)
{
	struct hub_sample sample;
	struct scp_sensor *sensor;
	int i;

	while (hub_ring_read(scp, HUB_SHM_DATA, wp, &sample)) {
		spin_lock(&scp->sample_lock);
		scp->samples++;
		scp->last_type = sample.type;
		scp->last_action = sample.action;
		sensor = sample.action == HUB_ACTION_DATA ? scp->sensor[sample.type] : NULL;
		if (sensor) {
			for (i = 0; i < ARRAY_SIZE(sensor->value); i++)
				sensor->value[i] = (s32)le32_to_cpu(sample.value[i]);
			sensor->count++;
			wake_up(&sensor->wait);
		} else {
			scp->other_samples++;
		}
		spin_unlock(&scp->sample_lock);
	}
}

static void hub_notified(struct scp *scp, const struct hub_notify *n)
{
	if (hub_crc8(n) != n->crc) {
		scp->bad_messages++;
		dev_warn_ratelimited(scp->dev, "message with a bad CRC: %*ph\n",
				     (int)sizeof(*n), n);
		return;
	}
	switch (n->command) {
	case HUB_NOTIFY_DATA:
	case HUB_NOTIFY_FULL:
		hub_take_samples(scp, le32_to_cpu(n->value[0]));
		break;
	case HUB_NOTIFY_READY:
		complete(&scp->hub_ready);
		break;
	case HUB_NOTIFY_LIST:
		scp->list_wp = le32_to_cpu(n->value[0]);
		complete(&scp->list_done);
		break;
	default:
		dev_dbg(scp->dev, "notify %u from sensor %u\n", n->command, n->type);
	}
}

static irqreturn_t scp_mbox_irq(int irq, void *priv)
{
	struct scp *scp = priv;
	u32 words[SCP_MBOX_WORDS], status;

	status = readl(scp->mbox + SCP_MBOX_CLR);
	if (!status)
		return IRQ_NONE;
	/* Copy before the acknowledge: the firmware may use a slot again at once */
	__ioread32_copy(words, scp->mbox, ARRAY_SIZE(words));
	writel(status, scp->mbox + SCP_MBOX_CLR);
	writel(0xff, scp->cfg + SCP_TO_SPM);
	scp_smc(scp, SCP_CONTROL, SCP_OP_CLEAR_SPM, SCP_CLEAR_SPM_ARG);

	if (status & BIT(scp_rx_ready.pin)) {
		scp->ready_size = words[scp_rx_ready.pin * 2];
		complete(&scp->ready);
	}
	if (status & BIT(scp_rx_logger.pin) &&
	    words[scp_rx_logger.pin * 2] == SCP_LOG_IPI_INIT) {
		/* It asks while it starts: scp_boot() looks again once it is up */
		WRITE_ONCE(scp->log_wanted, true);
		schedule_work(&scp->log_work);
	}
	if (status & BIT(scp_rx_error.pin))
		dev_err(scp->dev, "the firmware reports an error: %*ph\n",
			scp_rx_error.words * 4, &words[scp_rx_error.pin * 2]);
	if (status & BIT(scp_rx_ctrl.pin)) {
		memcpy(&scp->ack, &words[scp_rx_ctrl.pin * 2], sizeof(scp->ack));
		complete(&scp->ack_done);
	}
	if (status & BIT(scp_rx_notify.pin))
		hub_notified(scp, (void *)&words[scp_rx_notify.pin * 2]);
	return IRQ_HANDLED;
}

/* The firmware hung. Nobody restarts it here: the sensors just stop. */
static irqreturn_t scp_wdt_irq(int irq, void *priv)
{
	struct scp *scp = priv;

	if (!(readl(scp->core + SCP_CORE_WDT_IRQ) & BIT(0)))
		return IRQ_NONE;
	dev_err(scp->dev, "watchdog: status %#x pc %#x lr %#x\n",
		readl(scp->core + SCP_CORE_STATUS), readl(scp->core + SCP_CORE_PC),
		readl(scp->core + SCP_CORE_LR));
	writel(BIT(0), scp->core + SCP_CORE_WDT_IRQ);
	mutex_lock(&scp->send_lock);
	scp->up = false;
	mutex_unlock(&scp->send_lock);
	return IRQ_HANDLED;
}

/* The sensor hub */

static int hub_notify(struct scp *scp, u8 command)
{
	struct hub_notify n = { .command = command };
	int ret;

	mutex_lock(&scp->hub_lock);
	n.sequence = scp->sequence++;
	n.crc = hub_crc8(&n);
	ret = scp_send(scp, scp_tx_notify, &n, sizeof(n));
	mutex_unlock(&scp->hub_lock);
	return ret;
}

static int hub_control(struct scp *scp, u8 type, u8 command, const void *data, size_t len)
{
	struct hub_ctrl ctrl = { .type = type, .command = command, .length = len };
	int ret, tries;

	if (len > sizeof(ctrl.data))
		return -EINVAL;
	if (len)
		memcpy(ctrl.data, data, len);

	mutex_lock(&scp->hub_lock);
	for (tries = 0; tries < 5; tries++) {
		ctrl.sequence = scp->sequence++;
		ctrl.crc = hub_crc8(&ctrl);
		reinit_completion(&scp->ack_done);
		ret = scp_send(scp, scp_tx_ctrl, &ctrl, sizeof(ctrl));
		if (ret == -EHOSTDOWN)
			break;
		if (ret)
			continue;
		if (!wait_for_completion_timeout(&scp->ack_done,
						 msecs_to_jiffies(SCP_ACK_MS))) {
			ret = -ETIMEDOUT;
			continue;
		}
		if (scp->ack.crc != hub_crc8(&scp->ack) || scp->ack.sequence != ctrl.sequence ||
		    scp->ack.type != type || scp->ack.command != command)
			ret = -EBADMSG;
		else if (scp->ack.ret < 0)
			ret = -EREMOTEIO;
		else
			break;
	}
	mutex_unlock(&scp->hub_lock);
	if (ret)
		dev_err_ratelimited(scp->dev, "command %u to sensor %u: %d, answer %*ph\n",
				    command, type, ret, (int)sizeof(scp->ack), &scp->ack);
	return ret;
}

static int hub_share_memory(struct scp *scp)
{
	struct hub_shm_cmd cmd = {};
	int i, ret;

	for (i = 0; i < HUB_SHM_COUNT; i++)
		hub_ring_init(scp, i);
	for (i = 0; i < HUB_SHM_COUNT; i++) {
		cmd.entry[cmd.count].payload = i;
		cmd.entry[cmd.count].base =
			cpu_to_le32(scp->shm_phys + hub_shm_layout[i].offset);
		if (++cmd.count < ARRAY_SIZE(cmd.entry) && i < HUB_SHM_COUNT - 1)
			continue;
		ret = hub_control(scp, 0, HUB_CTRL_SHARE_MEMORY, &cmd, sizeof(cmd));
		if (ret)
			return ret;
		memset(&cmd, 0, sizeof(cmd));
	}
	return 0;
}

static int scp_sensor_set(struct scp_sensor *sensor, bool on)
{
	struct hub_batch batch = { .delay = cpu_to_le64(HUB_PERIOD_NS) };
	int ret;

	lockdep_assert_held(&sensor->lock);
	if (on)
		ret = hub_control(sensor->scp, sensor->type, HUB_CTRL_ENABLE, &batch,
				  sizeof(batch));
	else
		ret = hub_control(sensor->scp, sensor->type, HUB_CTRL_DISABLE, NULL, 0);
	if (!ret)
		sensor->on = on;
	return ret;
}

static void scp_sensor_idle(struct work_struct *work)
{
	struct scp_sensor *sensor = container_of(to_delayed_work(work), struct scp_sensor, idle);

	mutex_lock(&sensor->lock);
	if (sensor->on)
		scp_sensor_set(sensor, false);
	mutex_unlock(&sensor->lock);
}

/* A sensor runs from the first read until nobody has read it for a while */
static int scp_sensor_read(struct scp_sensor *sensor, unsigned int axis, int *value)
{
	struct scp *scp = sensor->scp;
	unsigned int before;
	int ret = 0;

	mutex_lock(&sensor->lock);
	if (sensor->held) {
		ret = -EBUSY;
		goto unlock;
	}
	if (!sensor->on) {
		spin_lock_irq(&scp->sample_lock);
		before = sensor->count;
		spin_unlock_irq(&scp->sample_lock);
		ret = scp_sensor_set(sensor, true);
		if (ret)
			goto unlock;
		/* The light sensor reports changes only: its last value stays good */
		if (!wait_event_timeout(sensor->wait, READ_ONCE(sensor->count) != before,
					msecs_to_jiffies(1000)) &&
		    !(sensor->type == HUB_TYPE_LIGHT && before))
			ret = -ETIMEDOUT;
	}
	mod_delayed_work(system_percpu_wq, &sensor->idle, msecs_to_jiffies(SCP_IDLE_MS));
	if (!ret) {
		spin_lock_irq(&scp->sample_lock);
		*value = sensor->value[axis];
		spin_unlock_irq(&scp->sample_lock);
	}
unlock:
	mutex_unlock(&sensor->lock);
	return ret;
}

static int scp_iio_read_raw(struct iio_dev *iio, const struct iio_chan_spec *chan,
			    int *val, int *val2, long mask)
{
	struct scp_sensor *sensor = iio_priv(iio);
	int ret;

	switch (mask) {
	case IIO_CHAN_INFO_RAW:
		ret = scp_sensor_read(sensor, chan->address, val);
		return ret ?: IIO_VAL_INT;
	case IIO_CHAN_INFO_SCALE:
		*val = 1;
		*val2 = sensor->gain;
		return IIO_VAL_FRACTIONAL;
	}
	return -EINVAL;
}

static const struct iio_info scp_iio_info = {
	.read_raw = scp_iio_read_raw,
};

static const struct iio_mount_matrix *
scp_iio_mount_matrix(const struct iio_dev *iio, const struct iio_chan_spec *chan)
{
	return &((struct scp_sensor *)iio_priv(iio))->orientation;
}

static const struct iio_chan_spec_ext_info scp_iio_ext_info[] = {
	IIO_MOUNT_MATRIX(IIO_SHARED_BY_TYPE, scp_iio_mount_matrix),
	{}
};

#define SCP_AXIS(_type, _axis) {						\
	.type = _type,								\
	.modified = 1,								\
	.channel2 = IIO_MOD_##_axis,						\
	.address = IIO_MOD_##_axis - IIO_MOD_X,					\
	.info_mask_separate = BIT(IIO_CHAN_INFO_RAW),				\
	.info_mask_shared_by_type = BIT(IIO_CHAN_INFO_SCALE),			\
	.ext_info = scp_iio_ext_info,						\
}

static const struct iio_chan_spec scp_accel_channels[] = {
	SCP_AXIS(IIO_ACCEL, X), SCP_AXIS(IIO_ACCEL, Y), SCP_AXIS(IIO_ACCEL, Z),
};

static const struct iio_chan_spec scp_gyro_channels[] = {
	SCP_AXIS(IIO_ANGL_VEL, X), SCP_AXIS(IIO_ANGL_VEL, Y), SCP_AXIS(IIO_ANGL_VEL, Z),
};

static const struct iio_chan_spec scp_light_channels[] = {
	{
		.type = IIO_LIGHT,
		.info_mask_separate = BIT(IIO_CHAN_INFO_RAW) | BIT(IIO_CHAN_INFO_SCALE),
	},
};

static void scp_sensor_stop(void *priv)
{
	struct scp_sensor *sensor = priv;
	struct scp *scp = sensor->scp;

	cancel_delayed_work_sync(&sensor->idle);
	mutex_lock(&sensor->lock);
	if (sensor->on)
		scp_sensor_set(sensor, false);
	mutex_unlock(&sensor->lock);
	spin_lock_irq(&scp->sample_lock);
	scp->sensor[sensor->type] = NULL;
	spin_unlock_irq(&scp->sample_lock);
}

static int scp_sensor_add(struct scp *scp, const struct hub_info *info)
{
	const struct iio_chan_spec *channels;
	struct scp_sensor *sensor;
	struct iio_dev *iio;
	int count, ret;

	switch (info->type) {
	case HUB_TYPE_ACCEL:
		channels = scp_accel_channels;
		count = ARRAY_SIZE(scp_accel_channels);
		break;
	case HUB_TYPE_GYRO:
		channels = scp_gyro_channels;
		count = ARRAY_SIZE(scp_gyro_channels);
		break;
	case HUB_TYPE_LIGHT:
		channels = scp_light_channels;
		count = ARRAY_SIZE(scp_light_channels);
		break;
	default:
		return 0;
	}
	if (scp->sensor[info->type])
		return 0;

	iio = devm_iio_device_alloc(scp->dev, sizeof(*sensor));
	if (!iio)
		return -ENOMEM;
	sensor = iio_priv(iio);
	sensor->scp = scp;
	sensor->type = info->type;
	sensor->gain = le32_to_cpu(info->gain);
	strscpy(sensor->name, info->name, sizeof(info->name));
	mutex_init(&sensor->lock);
	init_waitqueue_head(&sensor->wait);
	INIT_DELAYED_WORK(&sensor->idle, scp_sensor_idle);
	ret = iio_read_mount_matrix(scp->dev, &sensor->orientation);
	if (ret)
		return ret;

	iio->name = sensor->name;
	iio->info = &scp_iio_info;
	iio->channels = channels;
	iio->num_channels = count;
	iio->modes = INDIO_DIRECT_MODE;

	spin_lock_irq(&scp->sample_lock);
	scp->sensor[sensor->type] = sensor;
	spin_unlock_irq(&scp->sample_lock);
	ret = devm_add_action_or_reset(scp->dev, scp_sensor_stop, sensor);
	if (ret)
		return ret;
	return devm_iio_device_register(scp->dev, iio);
}

static int hub_list_sensors(struct scp *scp)
{
	struct hub_info info;
	int ret, count = 0;

	reinit_completion(&scp->list_done);
	ret = hub_notify(scp, HUB_NOTIFY_LIST);
	if (ret)
		return ret;
	if (!wait_for_completion_timeout(&scp->list_done, msecs_to_jiffies(1000)))
		return -ETIMEDOUT;
	while (hub_ring_read(scp, HUB_SHM_LIST, scp->list_wp, &info)) {
		if (!info.type || !info.gain)
			continue;
		dev_info(scp->dev, "sensor %u: %.16s (%.16s), gain %u\n", info.type,
			 info.name, info.vendor, le32_to_cpu(info.gain));
		ret = scp_sensor_add(scp, &info);
		if (ret)
			return ret;
		count++;
	}
	return count ? 0 : -ENODEV;
}

static int scp_boot(struct scp *scp)
{
	int ret;

	/*
	 * Never switched off again: a core whose clock stops answers nothing, and
	 * there is no way back to reset that has been tried on this machine.
	 */
	ret = clk_prepare_enable(scp->clk);
	if (ret)
		return ret;
	/* Not the program counter: it reads zero while the core sleeps too */
	if (readl(scp->core + SCP_CORE_SHM_ADDR)) {
		dev_info(scp->dev, "the firmware is already running\n");
		scp->was_running = true;
		goto up;
	}
	if (scp_smc(scp, SCP_DVFS_CONTROL, SCP_OP_RESOURCE, 1) ||
	    scp_smc(scp, SCP_CONTROL, SCP_OP_RESET_RELEASE, 0))
		return -EIO;
	if (!wait_for_completion_timeout(&scp->ready, msecs_to_jiffies(SCP_READY_MS))) {
		dev_err(scp->dev, "no ready message: status %#x pc %#x lr %#x\n",
			readl(scp->core + SCP_CORE_STATUS), readl(scp->core + SCP_CORE_PC),
			readl(scp->core + SCP_CORE_LR));
		return -ETIMEDOUT;
	}
	if (scp->ready_size != SCP_SRAM_SIZE) {
		dev_err(scp->dev, "the firmware reports an SRAM of %#x\n", scp->ready_size);
		return -EPROTO;
	}
up:
	mutex_lock(&scp->send_lock);
	scp->up = true;
	mutex_unlock(&scp->send_lock);
	if (READ_ONCE(scp->log_wanted))
		schedule_work(&scp->log_work);
	return 0;
}

/* debugfs */

static int scp_state_show(struct seq_file *s, void *unused)
{
	struct scp *scp = s->private;
	void __iomem *log = scp->shm + SCP_SHM_LOG;

	seq_printf(s, "up %d status %#x pc %#x lr %#x\n", scp->up,
		   readl(scp->core + SCP_CORE_STATUS), readl(scp->core + SCP_CORE_PC),
		   readl(scp->core + SCP_CORE_LR));
	seq_printf(s, "samples %u, of others %u, last type %u action %u, bad messages %u\n",
		   scp->samples, scp->other_samples, scp->last_type, scp->last_action,
		   scp->bad_messages);
	seq_printf(s, "log on %u read %#x write %#x\n", readl(log + 8),
		   readl(log + SCP_LOG_INFO_OFFSET), readl(log + SCP_LOG_INFO_OFFSET + 4));
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(scp_state);

/* What the firmware wrote since the last read. Nothing new reads as the end. */
static ssize_t scp_log_read(struct file *file, char __user *buf, size_t len, loff_t *ppos)
{
	struct scp *scp = file->private_data;
	void __iomem *log = scp->shm + SCP_SHM_LOG;
	u32 read = readl(log + SCP_LOG_INFO_OFFSET);
	u32 write = readl(log + SCP_LOG_INFO_OFFSET + 4);
	void *copy;

	if (read >= SCP_LOG_BUF_SIZE || write > SCP_LOG_BUF_SIZE)
		return -EIO;
	if (read == write)
		return 0;
	len = min3(len, (size_t)(read > write ? SCP_LOG_BUF_SIZE - read : write - read),
		   (size_t)SZ_4K);
	copy = kmalloc(len, GFP_KERNEL);
	if (!copy)
		return -ENOMEM;
	memcpy_fromio(copy, log + SCP_LOG_BUF_OFFSET + read, len);
	if (copy_to_user(buf, copy, len)) {
		kfree(copy);
		return -EFAULT;
	}
	kfree(copy);
	read += len;
	writel(read >= SCP_LOG_BUF_SIZE ? 0 : read, log + SCP_LOG_INFO_OFFSET);
	return len;
}

static const struct file_operations scp_log_fops = {
	.owner = THIS_MODULE,
	.open = simple_open,
	.read = scp_log_read,
};

static void scp_debugfs_remove(void *priv)
{
	debugfs_remove_recursive(((struct scp *)priv)->debugfs);
}

static void scp_down(void *priv)
{
	struct scp *scp = priv;

	cancel_work_sync(&scp->log_work);
	mutex_lock(&scp->send_lock);
	scp->up = false;
	mutex_unlock(&scp->send_lock);
}

static void __iomem *scp_map(struct platform_device *pdev, const char *name, bool memory,
			     struct resource **res)
{
	struct resource *r = platform_get_resource_byname(pdev, IORESOURCE_MEM, name);
	void __iomem *base;

	if (!r)
		return IOMEM_ERR_PTR(-EINVAL);
	if (res)
		*res = r;
	/* Not claimed: the shared memory is reserved, the awake register is infracfg's */
	base = memory ? devm_ioremap_wc(&pdev->dev, r->start, resource_size(r)) :
			devm_ioremap(&pdev->dev, r->start, resource_size(r));
	return base ?: IOMEM_ERR_PTR(-ENOMEM);
}

static int scp_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct resource *res;
	struct scp *scp;
	int irq, ret;

	scp = devm_kzalloc(dev, sizeof(*scp), GFP_KERNEL);
	if (!scp)
		return -ENOMEM;
	scp->dev = dev;
	mutex_init(&scp->send_lock);
	mutex_init(&scp->hub_lock);
	spin_lock_init(&scp->sample_lock);
	init_completion(&scp->ready);
	init_completion(&scp->ack_done);
	init_completion(&scp->hub_ready);
	init_completion(&scp->list_done);
	INIT_WORK(&scp->log_work, scp_log_work);

	scp->cfg = scp_map(pdev, "cfg", false, NULL);
	if (IS_ERR(scp->cfg))
		return PTR_ERR(scp->cfg);
	scp->core = scp_map(pdev, "core0", false, NULL);
	if (IS_ERR(scp->core))
		return PTR_ERR(scp->core);
	scp->mbox = scp_map(pdev, "mbox1", false, NULL);
	if (IS_ERR(scp->mbox))
		return PTR_ERR(scp->mbox);
	scp->awake = scp_map(pdev, "awake", false, NULL);
	if (IS_ERR(scp->awake))
		return PTR_ERR(scp->awake);
	scp->shm = scp_map(pdev, "shared", true, &res);
	if (IS_ERR(scp->shm))
		return PTR_ERR(scp->shm);
	if (resource_size(res) != SCP_SHM_SIZE)
		return dev_err_probe(dev, -EINVAL, "shared memory %pR\n", res);
	scp->shm_phys = res->start;

	/* Not a managed clock: see scp_boot() */
	scp->clk = clk_get(dev, NULL);
	if (IS_ERR(scp->clk))
		return dev_err_probe(dev, PTR_ERR(scp->clk), "clock\n");
	if (clk_get_rate(scp->clk) != 26000000) {
		dev_err(dev, "clock at %lu Hz\n", clk_get_rate(scp->clk));
		clk_put(scp->clk);
		return -EINVAL;
	}
	platform_set_drvdata(pdev, scp);

	irq = platform_get_irq_byname(pdev, "wdt");
	if (irq < 0)
		return irq;
	ret = devm_request_threaded_irq(dev, irq, NULL, scp_wdt_irq, IRQF_ONESHOT,
					"scp-wdt", scp);
	if (ret)
		return ret;
	irq = platform_get_irq_byname(pdev, "mbox1");
	if (irq < 0)
		return irq;
	ret = devm_request_threaded_irq(dev, irq, NULL, scp_mbox_irq, IRQF_ONESHOT,
					"scp-mbox1", scp);
	if (ret)
		return ret;

	ret = scp_boot(scp);
	if (ret)
		return dev_err_probe(dev, ret, "start\n");
	ret = devm_add_action_or_reset(dev, scp_down, scp);
	if (ret)
		return ret;

	scp->debugfs = debugfs_create_dir("mt6897-scp", NULL);
	debugfs_create_file("state", 0400, scp->debugfs, scp, &scp_state_fops);
	debugfs_create_file("log", 0400, scp->debugfs, scp, &scp_log_fops);
	ret = devm_add_action_or_reset(dev, scp_debugfs_remove, scp);
	if (ret)
		return ret;

	/*
	 * The hub waits for the kernel, then says itself that it is there. It says
	 * it once: after a reload of this module only its answers tell.
	 */
	ret = hub_notify(scp, HUB_NOTIFY_READY);
	if (ret)
		return dev_err_probe(dev, ret, "greeting\n");
	if (!wait_for_completion_timeout(&scp->hub_ready,
					 msecs_to_jiffies(scp->was_running ? 300 :
							  SCP_HUB_READY_MS)) &&
	    !scp->was_running)
		return dev_err_probe(dev, -ETIMEDOUT, "the sensor hub does not answer\n");
	ret = hub_share_memory(scp);
	if (ret)
		return dev_err_probe(dev, ret, "shared memory\n");
	ret = hub_list_sensors(scp);
	if (ret)
		return dev_err_probe(dev, ret, "sensor list\n");
	return 0;
}

/* The firmware goes on in a sleep: stop its sensors and its messages */
static int scp_suspend(struct device *dev)
{
	struct scp *scp = dev_get_drvdata(dev);
	int i;

	for (i = 0; i < ARRAY_SIZE(scp->sensor); i++) {
		struct scp_sensor *sensor = scp->sensor[i];

		if (!sensor)
			continue;
		mutex_lock(&sensor->lock);
		sensor->held = true;
		if (sensor->on)
			scp_sensor_set(sensor, false);
		mutex_unlock(&sensor->lock);
	}
	hub_control(scp, 0, HUB_CTRL_MASK_NOTIFY, NULL, 0);
	return 0;
}

static int scp_resume(struct device *dev)
{
	struct scp *scp = dev_get_drvdata(dev);
	int i;

	hub_control(scp, 0, HUB_CTRL_UNMASK_NOTIFY, NULL, 0);
	for (i = 0; i < ARRAY_SIZE(scp->sensor); i++) {
		struct scp_sensor *sensor = scp->sensor[i];

		if (!sensor)
			continue;
		mutex_lock(&sensor->lock);
		sensor->held = false;
		mutex_unlock(&sensor->lock);
	}
	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(scp_pm_ops, scp_suspend, scp_resume);

static const struct of_device_id scp_of_match[] = {
	{ .compatible = "mediatek,mt6897-scp-sensors" },
	{}
};
MODULE_DEVICE_TABLE(of, scp_of_match);

static struct platform_driver scp_driver = {
	.probe = scp_probe,
	.driver = {
		.name = "mt6897-scp-sensors",
		.of_match_table = scp_of_match,
		.pm = pm_sleep_ptr(&scp_pm_ops),
		.probe_type = PROBE_PREFER_ASYNCHRONOUS,
	},
};
module_platform_driver(scp_driver);

MODULE_DESCRIPTION("MediaTek MT6897 sensor coprocessor");
MODULE_LICENSE("GPL");
