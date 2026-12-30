// SPDX-License-Identifier: GPL-2.0
/*
 * MediaTek MT6897 APU (NPU) for the Lenovo TB375FC
 *
 * A RISC-V controller runs firmware that the boot loader left in memory and
 * that the secure monitor starts. Linux gives it a page table, a configuration
 * and message buffers, and sends it jobs. The controller asks to be powered off
 * when it has been idle, and boots by itself when power returns.
 *
 * The hypervisor keeps a copy of the page table for the hardware, one per boot,
 * so the module cannot be unloaded once the APU has been started.
 *
 * Sequence and layouts from MediaTek's GPL apusys driver.
 */
#include <linux/arm-smccc.h>
#include <linux/bitmap.h>
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/io-pgtable.h>
#include <linux/iommu.h>
#include <linux/iopoll.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pm.h>
#include <linux/sched/clock.h>
#include <linux/sizes.h>
#include <linux/slab.h>
#include <linux/soc/mediatek/mtk_sip_svc.h>
#include <linux/uaccess.h>
#include <linux/wait.h>
#include <linux/workqueue.h>
#include <clocksource/arm_arch_timer.h>

#include "tb375fc-apu.h"
#include "apu-dtbo.h"

#define SIP_APUSYS	MTK_SIP_SMC_CMD(0x51e)

enum {
	OP_DEVAPC_INIT = 7,
	OP_RV_RESET = 9,
	OP_RV_SETUP_BOOT = 10,
	OP_RV_START = 11,
	OP_PWR_RCX = 26,
	OP_RV_SETUP_APUMMU = 30,
};

/* The hardware walks a copy of the table, kept by the hypervisor */
#define HYP_SYNC	0xbb00ffa7
#define APU_TABLE	1

#define IOVA_CONF	0x40000000
#define IOVA_IPI	0x40020000
#define IOVA_LOG	0x40500000
#define IOVA_ITCM	0x40600000
#define IOVA_L1		0x40700000
#define IOVA_CMD	0x40800000
#define CMD_SIZE	SZ_64K
#define CMD_STAT	(CMD_SIZE - SZ_1K)
/* The firmware's table for jobs opens the 128 MiB from 1 GiB on */
#define IOVA_USER	0x41000000
#define IOVA_USER_END	0x48000000
#define GRANULE		SZ_64K
#define GRANULES	((IOVA_USER_END - IOVA_USER) / GRANULE)
#define ALLOC_MAX	SZ_32M
#define KEEP_MAX_MS	1000

/* Mailbox. The message itself goes through a shared page */
#define MBOX_IN		0x00	/* id, length, serial, checksum */
#define MBOX_OUT	0x20
#define MBOX_CONF	0x48
#define MBOX_IN_BUSY	0xc0
#define MBOX_OUT_IRQ	0xc4
#define MBOX_IN_MASK	0xd0
#define MBOX_SLOT	BIT(3)
/* Read by the power management of the firmware: speed limits and options */
#define MBOX_LIMIT(i)	(0x428 + (i) * 4)
#define MBOX_POWER_CFG	0x43c
#define IPI_OUT_OFFSET	256
#define IPI_MAX		256

enum {
	IPI_INIT = 0,
	IPI_NAME_SERVICE = 1,
	IPI_DEEP_IDLE = 2,
	IPI_MIDDLEWARE = 4,
	IPI_TIMESYNC = 10,
};

/* Before it powers itself off the controller stops us from sending messages */
enum {
	IDLE_LOCK = 0x5a00,
	IDLE_UNLOCK = 0x5a01,
	IDLE_POWER_DOWN = 0x5a02,
};

/* IOMMU registers. The first is the page table, the last ones start a flush */
#define MMU_TABLE	0x000
#define MMU_FLUSH	0x020
#define MMU_FLUSH_SEL	0x02c
#define MMU_MISC	0x050
#define MMU_CTRL	0x110
#define MMU_PROTECT	0x114
#define MMU_INT_L2	0x120
#define MMU_INT_MAIN	0x124
static const u16 mmu_saved[] = {
	0x0a0, 0x054, 0x048, MMU_MISC, MMU_CTRL, MMU_INT_L2, MMU_INT_MAIN, MMU_PROTECT, 0x118,
};

/*
 * The firmware spreads the jobs over 32 contexts after each power on, and over
 * the last 30 from then on. A job in the second context runs, reports success,
 * and its results never reach memory. After the first boot the fifth one has
 * failed as well, with or without the second. The cause is not known: these two
 * get a job that does nothing.
 */
#define CONTEXTS	32
#define CONTEXTS_LATER	30
#define BAD_CONTEXTS	(BIT(1) | BIT(4))

enum { JOB_NOTHING = 1 };
enum { BANK_INIT = 0, BANK_BACKUP = 2, BANK_RESTORE = 3 };

struct config_v1 {
	u32 magic, rev, entry_offset, size;
	u32 ramdump_offset, ramdump_type, ramdump_module;
	u64 time_offset, time_diff, time_diff_cycle;
	u32 entry[6];
	struct { u64 in, out; } __packed ipi;
	struct {
		u32 num, cfg_addr, cfg_size, algo[6], rst[3], dmem[3], imem[3];
		u32 iram[3], cmd[3], log[3], log_size[3];
	} __packed vpu;
	u32 chip[4];
	struct { u32 iova, iova_h, aov, aov_h, aov_sz, lbc_sz; } __packed log;
	struct { u32 boundary; u64 dram[32]; } __packed reviser;
	struct { u32 itcm0[5], l1_0[5], itcm1[5], l1_1[5]; } __packed mvpu;
} __packed;

struct mdw_msg {
	u64 sync;
	u32 id;
	s32 status;
	union {
		struct {
			u32 what, pad;
			u32 rsv[8];
			u64 stat_iova;
			u32 stat_size, rsv2;
		} __packed handshake;
		struct {
			u64 rsv, iova;
			u32 size;
		} __packed cmd;
		u8 raw[56];
	};
} __packed;
static_assert(sizeof(struct mdw_msg) == 72);

struct mdw_cmd {
	u64 session, id, inference;
	u32 pid, tgid;
	u32 priority, hardlimit, softlimit, fastmem_ms;
	u32 power_plcy, power_dtime, power_etime, app_type;
	u32 num_subcmds, subcmds, num_bufs, bufs;
	u32 table, adjacency, exec, num_links, links;
	u32 rsv[3];
	u8 adjacency_matrix[16];
	struct {
		u32 type, rsv[4], boost, rsv2[2], max_boost, rsv3[8], num_bufs, first_buf;
	} subcmd;
	u32 pad;
	/* the buffer list, the table's address and the results follow */
} __packed;
static_assert(sizeof(struct mdw_cmd) == 208);

struct mdw_buf {
	u64 iova;
	u32 size;
} __packed;

struct mdw_exec {
	u64 rets;
	s64 ret;
	u64 us, rsv;
	u32 driver_us, ip_us, rsv2[5];
	s32 sc_ret;
	u32 rsv3[3];
} __packed;
static_assert(sizeof(struct mdw_exec) == 76);

struct apu {
	struct device *dev;
	void __iomem *mbox, *rpc, *mmu[2];
	u32 saved[2][ARRAY_SIZE(mmu_saved)];
	struct miscdevice misc;


	struct config_v1 *conf;
	u8 *ipi, *cmd;

	/*
	 * One job, or one change of the page table, at a time. Both need the APU
	 * powered: see apu_get().
	 */
	struct mutex job_lock;
	u64 job_id;
	u32 jobs_since_on;
	struct io_pgtable_cfg pgcfg;
	struct io_pgtable_ops *pgt;
	DECLARE_BITMAP(used, GRANULES);
	dma_addr_t protect;	/* where accesses without a translation end up */

	struct mutex list_lock;	/* the allocations of each file */
	int irq;

	/*
	 * Sending, and everything the power requests of the controller change.
	 * Taken inside job_lock.
	 */
	struct mutex lock;
	wait_queue_head_t unlocked;
	bool started;		/* the firmware has been started in this boot */
	bool powered;
	bool locked;		/* it is about to power off */
	bool busy;		/* a job is on its way */
	bool broken;
	u32 tx_serial, power_ons;

	struct completion booted, replied;
	struct mdw_msg reply;
	u64 reply_sync;
};

/* A mapping of one open file */
struct apu_mem {
	struct list_head node;
	u32 iova, size;
	void *va;
	dma_addr_t pa;
	refcount_t refs;	/* the file and each mmap() */
	struct work_struct free_work;
	struct apu *apu;
};

struct apu_file {
	struct apu *apu;
	struct list_head mems;
};

static int smc(struct apu *apu, u32 op, u32 arg)
{
	struct arm_smccc_res res;

	arm_smccc_smc(SIP_APUSYS, op, arg, 0, 0, 0, 0, 0, &res);
	if (res.a0)
		dev_dbg(apu->dev, "smc %u/%u: %d\n", op, arg, (int)res.a0);
	return (int)res.a0;
}

static int secure_bank(int i, u32 op)
{
	struct arm_smccc_res res;

	arm_smccc_smc(MTK_SIP_KERNEL_IOMMU_CONTROL, op | 4 << 8 | i << 16 | 1 << 24,
		      0, 0, 0, 0, 0, 0, &res);
	return (int)res.a0;
}

/* ------------------------------------------------------------------------ */
/* translation: with job_lock held and the APU powered                      */

static void mmu_flush(struct apu *apu)
{
	int i;

	for (i = 0; i < 2; i++) {
		writel(3, apu->mmu[i] + MMU_FLUSH_SEL);
		writel(2, apu->mmu[i] + MMU_FLUSH);
	}
}

/* The table code asks for flushes that apu_map() and apu_unmap() do at the end */
static void no_flush_all(void *cookie)
{
}

static void no_flush_walk(unsigned long iova, size_t size, size_t granule, void *cookie)
{
}

static const struct iommu_flush_ops flush_ops = {
	.tlb_flush_all = no_flush_all,
	.tlb_flush_walk = no_flush_walk,
};

static int map_sync(struct apu *apu, u32 iova, u32 size)
{
	struct arm_smccc_res res;

	arm_smccc_smc(HYP_SYNC, iova, iova + size - 1, APU_TABLE, 0, 0, 0, 0, &res);
	mmu_flush(apu);
	if (res.a0)
		dev_err(apu->dev, "hypervisor refused %08x+%x: %ld\n", iova, size, (long)res.a0);
	return res.a0 ? -EIO : 0;
}

static int apu_unmap(struct apu *apu, u32 iova, u32 size)
{
	u32 done = 0;

	while (done < size) {
		size_t n = apu->pgt->unmap_pages(apu->pgt, iova + done, SZ_4K,
						 (size - done) / SZ_4K, NULL);

		if (!n)
			break;
		done += n;
	}
	return map_sync(apu, iova, size);
}

static int apu_map(struct apu *apu, u32 iova, dma_addr_t pa, u32 size)
{
	size_t done = 0;
	int ret;

	/* one call may stop at the end of a second level table */
	while (done < size) {
		size_t n = 0;

		ret = apu->pgt->map_pages(apu->pgt, iova + done, pa + done, SZ_4K,
					  (size - done) / SZ_4K, IOMMU_READ | IOMMU_WRITE,
					  GFP_KERNEL, &n);
		if (ret || !n) {
			if (done)
				apu_unmap(apu, iova, done);
			return ret ?: -ENOMEM;
		}
		done += n;
	}
	return map_sync(apu, iova, size);
}

static void *map_fixed(struct apu *apu, u32 iova, u32 size)
{
	dma_addr_t pa;
	void *va = dmam_alloc_coherent(apu->dev, size, &pa, GFP_KERNEL);

	return va && !apu_map(apu, iova, pa, size) ? va : NULL;
}

/* ------------------------------------------------------------------------ */
/* messages                                                                 */

static u32 csum(const void *data, u32 len)
{
	const u8 *p = data;
	u32 sum = 0, rest = 0, i;

	for (i = 0; i + 4 <= len; i += 4)
		sum += *(const u32 *)(p + i);
	for (; i < len; i++)
		rest |= p[i] << (i % 4) * 8;
	return sum + rest;
}

/* apu->lock held */
static int ipi_send(struct apu *apu, u32 id, const void *data, u32 len)
{
	u32 val;

	if (readl_poll_timeout(apu->mbox + MBOX_IN_BUSY, val, !(val & MBOX_SLOT), 20, 100000)) {
		dev_err(apu->dev, "the controller does not read its messages\n");
		return -EBUSY;
	}
	memcpy(apu->ipi + IPI_OUT_OFFSET, data, len);
	wmb();	/* the message goes before the doorbell */
	writel(id, apu->mbox + MBOX_IN);
	writel(len, apu->mbox + MBOX_IN + 4);
	writel(apu->tx_serial++, apu->mbox + MBOX_IN + 8);
	writel(csum(data, len), apu->mbox + MBOX_IN + 12);
	return 0;
}

/* apu->lock held */
static int power_wait_off(struct apu *apu)
{
	int i, j, ret;
	u32 val;
	const u32 ack[2] = { IDLE_POWER_DOWN, 0 };

	for (i = 0; i < 2; i++) {
		for (j = 0; j < ARRAY_SIZE(mmu_saved); j++)
			apu->saved[i][j] = readl(apu->mmu[i] + mmu_saved[j]);
		secure_bank(i, BANK_BACKUP);
	}
	/* from the answer on, its registers may be gone at any moment */
	disable_irq_nosync(apu->irq);
	apu->powered = false;
	ret = ipi_send(apu, IPI_DEEP_IDLE, ack, sizeof(ack));
	return ret ?: readl_poll_timeout(apu->rpc + 0x44, val, !(val & 1), 50, 500000);
}

static void deep_idle(struct apu *apu, u32 cmd)
{
	u32 ack[2] = { cmd, 0 };

	mutex_lock(&apu->lock);
	switch (cmd) {
	case IDLE_LOCK:
		if (apu->busy)
			ack[1] = 1;
		else
			apu->locked = true;
		ipi_send(apu, IPI_DEEP_IDLE, ack, sizeof(ack));
		break;
	case IDLE_UNLOCK:
		ipi_send(apu, IPI_DEEP_IDLE, ack, sizeof(ack));
		apu->locked = false;
		break;
	case IDLE_POWER_DOWN:
		if (power_wait_off(apu)) {
			dev_err(apu->dev, "did not power off\n");
			apu->broken = true;
		}
		apu->locked = false;
		break;
	default:
		dev_warn(apu->dev, "unknown idle request %x\n", cmd);
	}
	dev_dbg(apu->dev, "idle request %x, answered %u\n", cmd, ack[1]);
	mutex_unlock(&apu->lock);
	wake_up_all(&apu->unlocked);
}

static irqreturn_t apu_irq(int irq, void *data)
{
	struct apu *apu = data;
	u32 msg[IPI_MAX / 4] = {};
	u32 id, len, sum, irqs;
	u64 now;

	irqs = readl(apu->mbox + MBOX_OUT_IRQ);
	if (!irqs)
		return IRQ_NONE;
	id = readl(apu->mbox + MBOX_OUT);
	len = min(readl(apu->mbox + MBOX_OUT + 4), IPI_MAX);
	sum = readl(apu->mbox + MBOX_OUT + 12);
	rmb();	/* the message is read after its header */
	memcpy(msg, apu->ipi, len);
	writel(irqs, apu->mbox + MBOX_OUT_IRQ);
	if (sum != csum(msg, len)) {
		dev_err(apu->dev, "message %u with a bad checksum\n", id);
		return IRQ_HANDLED;
	}

	switch (id) {
	case IPI_INIT:
		complete(&apu->booted);
		break;
	case IPI_DEEP_IDLE:
		deep_idle(apu, msg[0]);
		break;
	case IPI_MIDDLEWARE:
		if (len >= sizeof(apu->reply) &&
		    ((struct mdw_msg *)msg)->sync == READ_ONCE(apu->reply_sync)) {
			memcpy(&apu->reply, msg, sizeof(apu->reply));
			complete(&apu->replied);
		}
		break;
	case IPI_TIMESYNC:
		now = sched_clock();
		mutex_lock(&apu->lock);
		ipi_send(apu, IPI_TIMESYNC, &now, sizeof(now));
		mutex_unlock(&apu->lock);
		break;
	case IPI_NAME_SERVICE:
		break;
	default:
		dev_dbg(apu->dev, "message %u ignored\n", id);
	}
	return IRQ_HANDLED;
}

/* ------------------------------------------------------------------------ */
/* power                                                                    */

static void set_times(struct apu *apu)
{
	u64 tick;

	apu->conf->time_offset = sched_clock();
	tick = arch_timer_read_counter();
	apu->conf->time_diff = tick * 1000 / 13 - apu->conf->time_offset;
	apu->conf->time_diff_cycle = tick - apu->conf->time_offset * 13 / 1000;
}

/* In the first power on only: the hypervisor takes the table from the IOMMUs */
static int config_init(struct apu *apu)
{
	struct config_v1 *conf;

	apu->conf = conf = map_fixed(apu, IOVA_CONF, SZ_4K);
	apu->ipi = map_fixed(apu, IOVA_IPI, SZ_4K);
	apu->cmd = map_fixed(apu, IOVA_CMD, CMD_SIZE);
	if (!conf || !apu->ipi || !apu->cmd || !map_fixed(apu, IOVA_LOG, SZ_1M) ||
	    !map_fixed(apu, IOVA_ITCM, SZ_256K) || !map_fixed(apu, IOVA_L1, SZ_1M))
		return -ENOMEM;

	conf->magic = 0xc0de0101;
	conf->rev = 1;
	conf->entry_offset = offsetof(struct config_v1, entry);
	conf->size = sizeof(*conf);
	conf->entry[0] = offsetof(struct config_v1, ipi);
	conf->entry[1] = offsetof(struct config_v1, vpu);
	conf->entry[2] = offsetof(struct config_v1, chip);
	conf->entry[3] = offsetof(struct config_v1, log);
	conf->entry[4] = offsetof(struct config_v1, reviser);
	conf->entry[5] = offsetof(struct config_v1, mvpu);
	conf->ipi.in = IOVA_IPI + IPI_OUT_OFFSET;
	conf->ipi.out = IOVA_IPI;
	conf->log.iova = IOVA_LOG;
	conf->mvpu.itcm0[0] = IOVA_ITCM;
	conf->mvpu.itcm1[0] = IOVA_ITCM + SZ_128K;
	conf->mvpu.l1_0[0] = IOVA_L1;
	conf->mvpu.l1_1[0] = IOVA_L1 + SZ_512K;
	writel(IOVA_CONF, apu->mbox + MBOX_CONF);
	return 0;
}

/* job_lock and apu->lock held */
static int power_on(struct apu *apu)
{
	u32 val;
	int i, j, ret;

	reinit_completion(&apu->booted);
	if (apu->started)
		set_times(apu);
	smc(apu, OP_PWR_RCX, 0);
	smc(apu, OP_PWR_RCX, 1);
	ret = readl_poll_timeout(apu->rpc + 0x44, val, val & 1, 50, 10000);
	ret = ret ?: readl_poll_timeout(apu->rpc + 0x34, val, val & BIT(13), 50, 10000);
	ret = ret ?: readl_poll_timeout(apu->rpc + 0x48, val, (val & 3) == 3, 50, 10000);
	if (ret) {
		dev_err(apu->dev, "no power\n");
		return ret;
	}
	smc(apu, OP_PWR_RCX, 2);

	for (i = 0; i < 2; i++) {
		void __iomem *b = apu->mmu[i];

		if (apu->started) {
			for (j = 0; j < ARRAY_SIZE(mmu_saved); j++)
				writel(apu->saved[i][j], b + mmu_saved[j]);
		} else {
			writel(readl(b + MMU_CTRL) | BIT(3) | BIT(1), b + MMU_CTRL);
			writel(0, b + MMU_MISC);
			writel(0x6f, b + MMU_INT_L2);
			writel(0x1fff, b + MMU_INT_MAIN);
			writel(lower_32_bits(apu->protect) | upper_32_bits(apu->protect),
			       b + MMU_PROTECT);
			secure_bank(i, BANK_INIT);
		}
		writel(apu->pgcfg.arm_v7s_cfg.ttbr, b + MMU_TABLE);
		if (apu->started)
			secure_bank(i, BANK_RESTORE);
	}
	mmu_flush(apu);
	apu->powered = true;
	apu->power_ons++;
	apu->jobs_since_on = 0;

	if (!apu->started) {
		apu->started = true;
		ret = config_init(apu);
		if (ret) {
			apu->broken = true;
			return ret;
		}
		set_times(apu);
		writel(readl(apu->mbox + MBOX_OUT_IRQ), apu->mbox + MBOX_OUT_IRQ);
	}
	writel(U32_MAX, apu->mbox + MBOX_LIMIT(0));
	writel(U32_MAX, apu->mbox + MBOX_LIMIT(1));
	writel(0, apu->mbox + MBOX_POWER_CFG);
	writel(~(u32)MBOX_SLOT, apu->mbox + MBOX_IN_MASK);
	enable_irq(apu->irq);

	if (apu->power_ons == 1) {
		smc(apu, OP_DEVAPC_INIT, 0);
		smc(apu, OP_RV_SETUP_APUMMU, 0);
		smc(apu, OP_RV_RESET, 0);
		smc(apu, OP_RV_SETUP_BOOT, 0);
		smc(apu, OP_RV_START, 0);
	}
	return 0;
}

/* ------------------------------------------------------------------------ */
/* jobs                                                                     */

/* job_lock held, and the APU kept powered */
static int middleware(struct apu *apu, struct mdw_msg *msg)
{
	int ret;

	msg->sync = 0x7000 + ++apu->job_id;
	reinit_completion(&apu->replied);
	WRITE_ONCE(apu->reply_sync, msg->sync);
	mutex_lock(&apu->lock);
	ret = ipi_send(apu, IPI_MIDDLEWARE, msg, sizeof(*msg));
	mutex_unlock(&apu->lock);
	if (!ret && !wait_for_completion_timeout(&apu->replied, 5 * HZ)) {
		dev_err(apu->dev, "no answer to a job\n");
		/* it may still write to memory */
		apu->broken = true;
		ret = -ETIMEDOUT;
	}
	WRITE_ONCE(apu->reply_sync, 0);
	return ret;
}

static int handshake(struct apu *apu)
{
	struct mdw_msg msg = {
		.id = 2,
		.handshake.stat_iova = IOVA_CMD + CMD_STAT,
		.handshake.stat_size = SZ_1K,
	};
	int ret = middleware(apu, &msg);

	if (!ret)
		dev_info(apu->dev, "firmware ready, middleware version %u\n",
			 apu->reply.handshake.rsv[2]);
	return ret;
}

/* job_lock held. Keeps the APU powered until apu_put() */
static int apu_get(struct apu *apu)
{
	bool boot;
	int ret = 0;

	mutex_lock(&apu->lock);
	while (apu->locked) {
		mutex_unlock(&apu->lock);
		if (!wait_event_timeout(apu->unlocked, !READ_ONCE(apu->locked), HZ))
			return -ETIMEDOUT;
		mutex_lock(&apu->lock);
	}
	if (apu->broken)
		ret = -EIO;
	boot = !ret && !apu->powered;
	if (boot)
		ret = power_on(apu);
	apu->busy = !ret;
	mutex_unlock(&apu->lock);

	if (boot && !ret && !wait_for_completion_timeout(&apu->booted, HZ)) {
		dev_err(apu->dev, "the firmware does not start\n");
		apu->broken = true;
		ret = -EIO;
	}
	if (boot && !ret && apu->power_ons == 1)
		ret = handshake(apu);
	if (ret)
		apu->busy = false;
	return ret;
}

static void apu_put(struct apu *apu)
{
	mutex_lock(&apu->lock);
	apu->busy = false;
	mutex_unlock(&apu->lock);
}

/*
 * job_lock held, and the APU kept powered. The buffers follow each other in
 * @data, each at a multiple of 256 bytes.
 */
static int run_job(struct apu *apu, struct apu_run *run, u8 *data)
{
	/* what a job may reach: 128 MiB from 1 GiB on, read and write */
	static const u8 table[20] = { [4] = 1, [12] = 1, [14] = 1 };
	struct mdw_msg msg = { .id = 1 };
	struct mdw_buf *list;
	struct mdw_exec *exec;
	struct mdw_cmd *c = (void *)apu->cmd;
	u32 at, i, start, *tab;
	u64 t0;
	int ret;

	at = sizeof(*c) + ALIGN(run->num_bufs * sizeof(*list), 16);
	tab = (void *)apu->cmd + at;
	exec = (void *)tab + 12;
	at = ALIGN(at + 12 + sizeof(*exec), 256);
	memset(c, 0, at);
	list = (void *)(c + 1);
	start = at;
	for (i = 0; i < run->num_bufs; i++) {
		list[i].iova = IOVA_CMD + at;
		list[i].size = run->bufs[i].size;
		at = ALIGN(at + run->bufs[i].size, 256);
	}
	memcpy(apu->cmd + start, data, at - start);
	memcpy(apu->cmd + at, table, sizeof(table));
	tab[0] = IOVA_CMD;
	tab[1] = IOVA_CMD + at;
	tab[2] = sizeof(table);

	c->session = 0x5000;
	c->id = apu->job_id + 1;
	c->pid = 1;
	c->tgid = 1;
	c->priority = 20;
	c->power_dtime = run->keep_ms;
	c->num_subcmds = 1;
	c->subcmds = offsetof(struct mdw_cmd, subcmd);
	c->num_bufs = run->num_bufs;
	c->bufs = sizeof(*c);
	c->table = (u8 *)tab - apu->cmd;
	c->adjacency = offsetof(struct mdw_cmd, adjacency_matrix);
	c->exec = (u8 *)exec - apu->cmd;
	c->subcmd.type = run->type;
	c->subcmd.boost = run->boost;
	c->subcmd.max_boost = 100;
	c->subcmd.num_bufs = run->num_bufs;

	msg.cmd.iova = IOVA_CMD;
	msg.cmd.size = c->exec + sizeof(*exec);
	apu->jobs_since_on++;
	t0 = ktime_get_ns();
	ret = middleware(apu, &msg);
	run->total_us = (ktime_get_ns() - t0) / 1000;
	if (ret)
		return ret;
	run->status = apu->reply.status ?: exec->sc_ret;
	run->ip_us = exec->ip_us;
	memcpy(data, apu->cmd + start, at - start);
	return 0;
}

/* job_lock held, and the APU kept powered */
static int run_nothing(struct apu *apu)
{
	u8 nothing[256] = {};
	struct apu_run run = {
		.type = JOB_NOTHING,
		.num_bufs = 1,
		.bufs[0].size = 64,
	};

	return run_job(apu, &run, nothing);
}

/* job_lock held, and the APU kept powered */
static int skip_bad_contexts(struct apu *apu)
{
	int ret = 0;

	while (!ret) {
		u32 n = apu->jobs_since_on;

		if (n >= CONTEXTS)
			n = (n - CONTEXTS) % CONTEXTS_LATER;
		if (!(BAD_CONTEXTS & BIT(n)))
			break;
		ret = run_nothing(apu);
	}
	return ret;
}

/*
 * job_lock held, and the APU kept powered. The controller only asks to be
 * powered off after a job, so a change of the page table needs one as well.
 */
static void run_nothing_if_unused(struct apu *apu)
{
	if (!apu->jobs_since_on)
		run_nothing(apu);
}

static long apu_run(struct apu *apu, struct apu_run __user *arg)
{
	struct apu_run *run __free(kfree) = memdup_user(arg, sizeof(*arg));
	u8 *data __free(kvfree) = NULL;
	u32 i, at, total = 0;
	long ret;

	if (IS_ERR(run))
		return PTR_ERR(no_free_ptr(run));
	if (!run->num_bufs || run->num_bufs > APU_MAX_BUFS || run->boost > 100 ||
	    run->keep_ms > KEEP_MAX_MS)
		return -EINVAL;
	for (i = 0; i < run->num_bufs; i++) {
		if (!run->bufs[i].size || run->bufs[i].size > SZ_32K)
			return -EINVAL;
		total += ALIGN(run->bufs[i].size, 256);
	}
	if (total > CMD_STAT - SZ_2K)
		return -E2BIG;
	data = kvzalloc(total, GFP_KERNEL);
	if (!data)
		return -ENOMEM;
	for (i = 0, at = 0; i < run->num_bufs; at += ALIGN(run->bufs[i++].size, 256))
		if (copy_from_user(data + at, u64_to_user_ptr(run->bufs[i].ptr),
				   run->bufs[i].size))
			return -EFAULT;

	ret = mutex_lock_interruptible(&apu->job_lock);
	if (ret)
		return ret;
	ret = apu_get(apu);
	if (!ret) {
		ret = skip_bad_contexts(apu) ?: run_job(apu, run, data);
		apu_put(apu);
	}
	run->power_ons = apu->power_ons;
	mutex_unlock(&apu->job_lock);
	if (ret)
		return ret;

	for (i = 0, at = 0; i < run->num_bufs; at += ALIGN(run->bufs[i++].size, 256))
		if (copy_to_user(u64_to_user_ptr(run->bufs[i].ptr), data + at,
				 run->bufs[i].size))
			return -EFAULT;
	return copy_to_user(arg, run, sizeof(*run)) ? -EFAULT : 0;
}

/* ------------------------------------------------------------------------ */
/* memory                                                                   */

static void mem_free_work(struct work_struct *work)
{
	struct apu_mem *mem = container_of(work, struct apu_mem, free_work);
	struct apu *apu = mem->apu;
	int ret;

	mutex_lock(&apu->job_lock);
	ret = apu_get(apu);
	if (!ret) {
		ret = apu_unmap(apu, mem->iova, mem->size);
		if (!ret)
			bitmap_clear(apu->used, (mem->iova - IOVA_USER) / GRANULE,
				     mem->size / GRANULE);
		run_nothing_if_unused(apu);
		apu_put(apu);
	}
	mutex_unlock(&apu->job_lock);
	/* memory that the APU may still reach is better lost than reused */
	if (!ret)
		dma_free_coherent(apu->dev, mem->size, mem->va, mem->pa);
	kfree(mem);
}

/* May be called with the mmap lock held: do not make it wait for a job */
static void mem_put(struct apu_mem *mem)
{
	if (refcount_dec_and_test(&mem->refs))
		queue_work(system_freezable_wq, &mem->free_work);
}

static long apu_alloc(struct apu_file *f, struct apu_alloc __user *arg)
{
	struct apu *apu = f->apu;
	struct apu_alloc a;
	struct apu_mem *mem;
	unsigned long at;
	int ret;

	if (copy_from_user(&a, arg, sizeof(a)))
		return -EFAULT;
	if (!a.size || a.size > ALLOC_MAX)
		return -EINVAL;
	a.size = ALIGN(a.size, GRANULE);
	mem = kzalloc(sizeof(*mem), GFP_KERNEL);
	if (!mem)
		return -ENOMEM;
	mem->apu = apu;
	mem->size = a.size;
	refcount_set(&mem->refs, 1);
	INIT_WORK(&mem->free_work, mem_free_work);
	mem->va = dma_alloc_coherent(apu->dev, a.size, &mem->pa, GFP_KERNEL);
	if (!mem->va) {
		kfree(mem);
		return -ENOMEM;
	}

	mutex_lock(&apu->job_lock);
	ret = apu_get(apu);
	if (!ret) {
		at = bitmap_find_next_zero_area(apu->used, GRANULES, 0, a.size / GRANULE, 0);
		mem->iova = IOVA_USER + at * GRANULE;
		ret = at < GRANULES ? apu_map(apu, mem->iova, mem->pa, a.size) : -ENOSPC;
		if (!ret)
			bitmap_set(apu->used, at, a.size / GRANULE);
		run_nothing_if_unused(apu);
		apu_put(apu);
	}
	mutex_unlock(&apu->job_lock);
	if (ret) {
		dma_free_coherent(apu->dev, a.size, mem->va, mem->pa);
		kfree(mem);
		return ret;
	}
	a.iova = mem->iova;
	mutex_lock(&apu->list_lock);
	list_add(&mem->node, &f->mems);
	mutex_unlock(&apu->list_lock);
	/* it stays until the file is closed, or until APU_IOC_FREE */
	return copy_to_user(arg, &a, sizeof(a)) ? -EFAULT : 0;
}

/* list_lock held */
static struct apu_mem *mem_find(struct apu_file *f, u32 iova)
{
	struct apu_mem *mem;

	list_for_each_entry(mem, &f->mems, node)
		if (mem->iova == iova)
			return mem;
	return NULL;
}

static long apu_free(struct apu_file *f, u32 __user *arg)
{
	struct apu_mem *mem;
	u32 iova;

	if (get_user(iova, arg))
		return -EFAULT;
	mutex_lock(&f->apu->list_lock);
	mem = mem_find(f, iova);
	if (mem)
		list_del(&mem->node);
	mutex_unlock(&f->apu->list_lock);
	if (!mem)
		return -ENOENT;
	mem_put(mem);
	return 0;
}

static void apu_vm_open(struct vm_area_struct *vma)
{
	refcount_inc(&((struct apu_mem *)vma->vm_private_data)->refs);
}

static void apu_vm_close(struct vm_area_struct *vma)
{
	mem_put(vma->vm_private_data);
}

static const struct vm_operations_struct apu_vm_ops = {
	.open = apu_vm_open,
	.close = apu_vm_close,
};

static int apu_mmap(struct file *file, struct vm_area_struct *vma)
{
	struct apu_file *f = file->private_data;
	struct apu_mem *mem;
	int ret;

	mutex_lock(&f->apu->list_lock);
	mem = mem_find(f, vma->vm_pgoff << PAGE_SHIFT);
	if (mem)
		refcount_inc(&mem->refs);
	mutex_unlock(&f->apu->list_lock);
	if (!mem)
		return -EINVAL;
	vma->vm_pgoff = 0;
	ret = dma_mmap_coherent(f->apu->dev, vma, mem->va, mem->pa, mem->size);
	if (ret) {
		mem_put(mem);
		return ret;
	}
	vma->vm_private_data = mem;
	vma->vm_ops = &apu_vm_ops;
	return 0;
}

static int apu_open(struct inode *inode, struct file *file)
{
	struct apu_file *f = kzalloc(sizeof(*f), GFP_KERNEL);

	if (!f)
		return -ENOMEM;
	f->apu = container_of(file->private_data, struct apu, misc);
	INIT_LIST_HEAD(&f->mems);
	file->private_data = f;
	return 0;
}

static int apu_release(struct inode *inode, struct file *file)
{
	struct apu_file *f = file->private_data;
	struct apu_mem *mem, *tmp;

	list_for_each_entry_safe(mem, tmp, &f->mems, node)
		mem_put(mem);
	kfree(f);
	return 0;
}

static long apu_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct apu_file *f = file->private_data;

	switch (cmd) {
	case APU_IOC_ALLOC:
		return apu_alloc(f, (void __user *)arg);
	case APU_IOC_FREE:
		return apu_free(f, (void __user *)arg);
	case APU_IOC_RUN:
		return apu_run(f->apu, (void __user *)arg);
	}
	return -ENOTTY;
}

static const struct file_operations apu_fops = {
	.owner = THIS_MODULE,
	.open = apu_open,
	.release = apu_release,
	.unlocked_ioctl = apu_ioctl,
	.mmap = apu_mmap,
};

/* ------------------------------------------------------------------------ */

static ssize_t state_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct apu *apu = container_of(dev_get_drvdata(dev), struct apu, misc);

	return sysfs_emit(buf, "%s\n", apu->broken ? "error" : apu->powered ? "on" : "off");
}
static DEVICE_ATTR_RO(state);

static ssize_t power_ons_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct apu *apu = container_of(dev_get_drvdata(dev), struct apu, misc);

	return sysfs_emit(buf, "%u\n", apu->power_ons);
}
static DEVICE_ATTR_RO(power_ons);

static struct attribute *apu_attrs[] = {
	&dev_attr_state.attr,
	&dev_attr_power_ons.attr,
	NULL
};
ATTRIBUTE_GROUPS(apu);

/*
 * The controller powers itself off after the time the last job asked for, or
 * five seconds after the first boot. Programs and memory releases are frozen.
 */
static int apu_suspend(struct device *dev)
{
	struct apu *apu = dev_get_drvdata(dev);

	if (!wait_event_timeout(apu->unlocked, !READ_ONCE(apu->powered), 6 * HZ)) {
		dev_err(dev, "still powered\n");
		return -EBUSY;
	}
	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(apu_pm_ops, apu_suspend, NULL);

static int apu_probe(struct platform_device *pdev)
{
	static const char * const regs[] = { "mbox", "rpc", "iommu0", "iommu1" };
	struct device *dev = &pdev->dev;
	void __iomem *base[ARRAY_SIZE(regs)];
	struct apu *apu;
	int i, ret;

	apu = devm_kzalloc(dev, sizeof(*apu), GFP_KERNEL);
	if (!apu)
		return -ENOMEM;
	apu->dev = dev;
	platform_set_drvdata(pdev, apu);
	mutex_init(&apu->list_lock);
	mutex_init(&apu->job_lock);
	mutex_init(&apu->lock);
	init_waitqueue_head(&apu->unlocked);
	init_completion(&apu->booted);
	init_completion(&apu->replied);
	for (i = 0; i < ARRAY_SIZE(regs); i++) {
		base[i] = devm_platform_ioremap_resource_byname(pdev, regs[i]);
		if (IS_ERR(base[i]))
			return PTR_ERR(base[i]);
	}
	apu->mbox = base[0];
	apu->rpc = base[1];
	apu->mmu[0] = base[2];
	apu->mmu[1] = base[3];
	if (readl(apu->rpc + 0x44) & 1)
		return dev_err_probe(dev, -EBUSY, "already running, restart the tablet first\n");
	apu->irq = platform_get_irq(pdev, 0);
	if (apu->irq < 0)
		return apu->irq;
	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(35));
	if (ret)
		return ret;

	if (!dmam_alloc_coherent(dev, SZ_4K, &apu->protect, GFP_KERNEL))
		return -ENOMEM;
	apu->pgcfg = (struct io_pgtable_cfg) {
		.quirks = IO_PGTABLE_QUIRK_ARM_NS | IO_PGTABLE_QUIRK_NO_PERMS |
			  IO_PGTABLE_QUIRK_ARM_MTK_EXT | IO_PGTABLE_QUIRK_ARM_MTK_TTBR_EXT,
		.pgsize_bitmap = SZ_4K | SZ_64K | SZ_1M | SZ_16M,
		.ias = 34, .oas = 35,
		.tlb = &flush_ops,
		.iommu_dev = dev,
	};
	apu->pgt = alloc_io_pgtable_ops(ARM_V7S, &apu->pgcfg, apu);
	if (!apu->pgt)
		return -ENOMEM;
	ret = devm_request_threaded_irq(dev, apu->irq, NULL, apu_irq,
					IRQF_ONESHOT | IRQF_NO_AUTOEN, dev_name(dev), apu);
	if (ret)
		return ret;
	apu->misc = (struct miscdevice) {
		.minor = MISC_DYNAMIC_MINOR,
		.name = "apu",
		.fops = &apu_fops,
		.parent = dev,
		.groups = apu_groups,
		/* programs share one address space on the APU: root only */
		.mode = 0600,
	};
	return misc_register(&apu->misc);
}

static const struct of_device_id apu_match[] = {
	{ .compatible = "lenovo,tb375fc-apu" },
	{ }
};
MODULE_DEVICE_TABLE(of, apu_match);

static struct platform_driver apu_driver = {
	.probe = apu_probe,
	.driver = {
		.name = "tb375fc-apu",
		.of_match_table = apu_match,
		.pm = pm_sleep_ptr(&apu_pm_ops),
		/* the hypervisor holds on to the page table */
		.suppress_bind_attrs = true,
	},
};

static int __init apu_init(void)
{
	int ret, id;

	if (!of_machine_is_compatible("lenovo,tb375fc"))
		return -ENODEV;
	ret = platform_driver_register(&apu_driver);
	if (ret)
		return ret;
	ret = of_overlay_fdt_apply(apu_dtbo, apu_dtbo_len, &id, NULL);
	if (ret) {
		of_overlay_remove(&id);
		platform_driver_unregister(&apu_driver);
		return ret;
	}
	/* the table is in the hypervisor from here on */
	__module_get(THIS_MODULE);
	return 0;
}
module_init(apu_init);

MODULE_DESCRIPTION("MediaTek MT6897 APU on the Lenovo TB375FC");
MODULE_LICENSE("GPL");
