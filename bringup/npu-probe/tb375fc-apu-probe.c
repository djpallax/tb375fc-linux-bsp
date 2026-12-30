// SPDX-License-Identifier: GPL-2.0
/*
 * Bring-up of the MT6897 APU controller: translation, configuration, boot, and
 * a device to send it jobs from user space. For root only, and once per boot:
 * the hypervisor keeps a copy of the page table, so it cannot be unloaded.
 *
 * The firmware is loaded by the boot loader and started by the secure
 * monitor; Linux supplies its page table, configuration and message buffers.
 * Sequence and layouts from MediaTek's GPL apusys driver.
 */
#include <linux/arm-smccc.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/io.h>
#include <linux/io-pgtable.h>
#include <linux/iommu.h>
#include <linux/iopoll.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>
#include <linux/sched/clock.h>
#include <linux/sizes.h>
#include <linux/soc/mediatek/mtk_sip_svc.h>
#include <linux/suspend.h>
#include <linux/uaccess.h>
#include <clocksource/arm_arch_timer.h>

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
#define HYP_SYNC		0xbb00ffa7
#define APU_TABLE		1

#define IOVA_CONF	0x40000000
#define IOVA_IPI	0x40020000
#define IOVA_LOG	0x40500000
#define IOVA_ITCM	0x40600000
#define IOVA_L1		0x40700000
#define IOVA_BUF	0x41000000
#define BUF_SIZE	SZ_4M

#define IPI_DEEP_IDLE	2
#define DPIDLE_LOCK	0x5a00

struct apu_xfer {
	__u32 id, len, timeout_ms, reply_id;
	__u8 data[256];
};
#define APU_XFER	_IOWR('A', 0x40, struct apu_xfer)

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

static struct platform_device *pdev;
static void __iomem *mbox, *rpc, *mmu[2];
static struct io_pgtable_cfg pgcfg;
static struct io_pgtable_ops *pgt;
static struct config_v1 *conf;
static u8 *ipi;
static void *buf;
static dma_addr_t buf_pa;
static u32 tx_serial;
static DEFINE_MUTEX(lock);

static long smc(u32 op, u32 arg)
{
	struct arm_smccc_res res;

	arm_smccc_smc(SIP_APUSYS, op, arg, 0, 0, 0, 0, 0, &res);
	pr_info("apu: smc %u/%u -> %d\n", op, arg, (int)res.a0);
	return (int)res.a0;
}

static void tlb_all(void *cookie)
{
	int i;

	for (i = 0; i < 2; i++) {
		writel(3, mmu[i] + 0x2c);
		writel(2, mmu[i] + 0x20);
	}
}

static void tlb_walk(unsigned long iova, size_t size, size_t granule, void *c)
{
	tlb_all(c);
}

static const struct iommu_flush_ops tlb_ops = {
	.tlb_flush_all = tlb_all,
	.tlb_flush_walk = tlb_walk,
};

static void *map_buf(u32 iova, size_t size, dma_addr_t *pap)
{
	dma_addr_t pa;
	void *va = dma_alloc_coherent(&pdev->dev, size, &pa, GFP_KERNEL);
	struct arm_smccc_res res;
	size_t done = 0;

	if (!va)
		return NULL;
	if (pgt->map_pages(pgt, iova, pa, SZ_4K, size / SZ_4K,
			   IOMMU_READ | IOMMU_WRITE, GFP_KERNEL, &done)) {
		pr_err("apu: map %08x failed\n", iova);
		return NULL;
	}
	/* one call may stop at the end of a second level table */
	while (done < size) {
		size_t more = 0;

		if (pgt->map_pages(pgt, iova + done, pa + done, SZ_4K,
				   (size - done) / SZ_4K,
				   IOMMU_READ | IOMMU_WRITE, GFP_KERNEL, &more) || !more)
			return NULL;
		done += more;
	}
	arm_smccc_smc(HYP_SYNC, iova, iova + size - 1, APU_TABLE, 0, 0, 0, 0, &res);
	if (res.a0) {
		pr_err("apu: hypervisor refused %08x: %ld\n", iova, (long)res.a0);
		return NULL;
	}
	if (pap)
		*pap = pa;
	return va;
}

static int power_on(void)
{
	u32 val;
	int ret;

	smc(OP_PWR_RCX, 0);
	smc(OP_PWR_RCX, 1);
	ret = readl_poll_timeout(rpc + 0x44, val, val & 1, 50, 10000);
	ret = ret ?: readl_poll_timeout(rpc + 0x34, val, val & BIT(13), 50, 10000);
	ret = ret ?: readl_poll_timeout(rpc + 0x48, val, (val & 3) == 3, 50, 10000);
	if (!ret)
		smc(OP_PWR_RCX, 2);
	return ret;
}

static int mmu_init(void)
{
	dma_addr_t protect;
	struct arm_smccc_res res;
	int i;

	if (!dma_alloc_coherent(&pdev->dev, SZ_4K, &protect, GFP_KERNEL))
		return -ENOMEM;
	pgcfg = (struct io_pgtable_cfg) {
		.quirks = IO_PGTABLE_QUIRK_ARM_NS | IO_PGTABLE_QUIRK_NO_PERMS |
			  IO_PGTABLE_QUIRK_ARM_MTK_EXT |
			  IO_PGTABLE_QUIRK_ARM_MTK_TTBR_EXT,
		.pgsize_bitmap = SZ_4K | SZ_64K | SZ_1M | SZ_16M,
		.ias = 34, .oas = 35,
		.tlb = &tlb_ops, .iommu_dev = &pdev->dev,
	};
	pgt = alloc_io_pgtable_ops(ARM_V7S, &pgcfg, NULL);
	if (!pgt)
		return -ENOMEM;
	for (i = 0; i < 2; i++) {
		void __iomem *b = mmu[i];

		pr_info("apu: mmu%d was pt %08x ctrl %08x misc %08x\n", i,
			readl(b), readl(b + 0x110), readl(b + 0x48));
		writel(readl(b + 0x110) | BIT(3) | BIT(1), b + 0x110);
		writel(0, b + 0x50);
		writel(0x6f, b + 0x120);
		writel(0x1fff, b + 0x124);
		writel(lower_32_bits(protect) | upper_32_bits(protect), b + 0x114);
		arm_smccc_smc(MTK_SIP_KERNEL_IOMMU_CONTROL,
			      0 | 4 << 8 | i << 16 | 1 << 24, 0, 0, 0, 0, 0, 0, &res);
		writel(pgcfg.arm_v7s_cfg.ttbr, b);
		pr_info("apu: mmu%d secure bank %d, pt %08x (%08x)\n", i,
			(int)res.a0, readl(b), pgcfg.arm_v7s_cfg.ttbr);
	}
	tlb_all(NULL);
	return 0;
}

static int config_init(void)
{
	void *itcm, *l1, *logbuf;
	u64 tick;

	conf = map_buf(IOVA_CONF, SZ_4K, NULL);
	ipi = map_buf(IOVA_IPI, SZ_4K, NULL);
	logbuf = map_buf(IOVA_LOG, SZ_1M, NULL);
	itcm = map_buf(IOVA_ITCM, SZ_256K, NULL);
	l1 = map_buf(IOVA_L1, SZ_1M, NULL);
	buf = map_buf(IOVA_BUF, BUF_SIZE, &buf_pa);
	if (!conf || !ipi || !logbuf || !itcm || !l1 || !buf)
		return -ENOMEM;
	tlb_all(NULL);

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
	conf->ipi.in = IOVA_IPI + 256;
	conf->ipi.out = IOVA_IPI;
	conf->log.iova = IOVA_LOG;
	conf->mvpu.itcm0[0] = IOVA_ITCM;
	conf->mvpu.itcm1[0] = IOVA_ITCM + SZ_128K;
	conf->mvpu.l1_0[0] = IOVA_L1;
	conf->mvpu.l1_1[0] = IOVA_L1 + SZ_512K;
	conf->time_offset = sched_clock();
	tick = arch_timer_read_counter();
	conf->time_diff = tick * 1000 / 13 - conf->time_offset;
	conf->time_diff_cycle = tick - conf->time_offset * 13 / 1000;
	writel(IOVA_CONF, mbox + 0x48);
	writel(~(u32)BIT(3), mbox + 0xd0);
	writel(readl(mbox + 0xc4), mbox + 0xc4);
	return 0;
}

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

static int ipi_send(u32 id, const void *data, u32 len)
{
	int i;

	for (i = 0; i < 1000 && readl(mbox + 0xc0) & BIT(3); i++)
		usleep_range(100, 200);
	if (i == 1000) {
		pr_err("apu: inbox busy %08x\n", readl(mbox + 0xc0));
		return -EBUSY;
	}
	memcpy(ipi + 256, data, len);
	wmb();
	writel(id, mbox);
	writel(len, mbox + 4);
	writel(tx_serial++, mbox + 8);
	writel(csum(data, len), mbox + 12);
	return 0;
}

/* Returns the message id, or -1 if none came in time */
static int ipi_recv(void *data, u32 size, int ms)
{
	int i;

	for (i = 0; i < ms * 5; i++) {
		u32 id, len, sum;

		if (!readl(mbox + 0xc4)) {
			usleep_range(200, 250);
			continue;
		}
		id = readl(mbox + 0x20);
		len = min(readl(mbox + 0x24), 256u);
		sum = readl(mbox + 0x2c);
		rmb();
		memset(data, 0, size);
		memcpy(data, ipi, min(len, size));
		if (sum != csum(ipi, len))
			pr_err("apu: message %u has a bad checksum\n", id);
		writel(readl(mbox + 0xc4), mbox + 0xc4);
		return id;
	}
	return -1;
}

static int boot(void)
{
	u32 msg[64];

	smc(OP_DEVAPC_INIT, 0);
	smc(OP_RV_SETUP_APUMMU, 0);
	smc(OP_RV_RESET, 0);
	smc(OP_RV_SETUP_BOOT, 0);
	smc(OP_RV_START, 0);
	/* the first message carries the version of the firmware */
	if (ipi_recv(msg, sizeof(msg), 1000) != 0)
		return -ETIMEDOUT;
	print_hex_dump(KERN_INFO, "apu: ", DUMP_PREFIX_OFFSET, 16, 1, msg, 64, true);
	return 0;
}

static long apu_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	void __user *user = (void __user *)arg;
	struct apu_xfer *x;
	unsigned long end;
	long ret = 0;
	int id;

	if (cmd != APU_XFER)
		return -ENOTTY;
	x = memdup_user(user, sizeof(*x));
	if (IS_ERR(x))
		return PTR_ERR(x);
	if (x->len > sizeof(x->data) || x->timeout_ms > 10000) {
		kfree(x);
		return -EINVAL;
	}
	mutex_lock(&lock);
	if (x->len)
		ret = ipi_send(x->id, x->data, x->len);
	end = jiffies + msecs_to_jiffies(x->timeout_ms);
	while (!ret) {
		u32 *w = (u32 *)x->data;

		id = ipi_recv(x->data, sizeof(x->data), 5);
		if (id == IPI_DEEP_IDLE) {
			/* "busy" keeps the controller powered */
			u32 ack[2] = { w[0], w[0] == DPIDLE_LOCK ? 1 : 0 };

			ret = ipi_send(IPI_DEEP_IDLE, ack, sizeof(ack));
		} else if (id >= 0) {
			x->reply_id = id;
			break;
		} else if (time_after(jiffies, end)) {
			ret = -ETIMEDOUT;
		}
	}
	mutex_unlock(&lock);
	if (!ret && copy_to_user(user, x, sizeof(*x)))
		ret = -EFAULT;
	kfree(x);
	return ret;
}

static int apu_mmap(struct file *file, struct vm_area_struct *vma)
{
	return dma_mmap_coherent(&pdev->dev, vma, buf, buf_pa, BUF_SIZE);
}

static const struct file_operations apu_fops = {
	.owner = THIS_MODULE,
	.unlocked_ioctl = apu_ioctl,
	.mmap = apu_mmap,
};

static struct miscdevice apu_misc = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "apu0",
	.fops = &apu_fops,
	.mode = 0600,
};

/* Not tried yet: refuse rather than risk a hang */
static int apu_pm(struct notifier_block *nb, unsigned long event, void *data)
{
	return event == PM_SUSPEND_PREPARE ? NOTIFY_BAD : NOTIFY_DONE;
}

static struct notifier_block apu_pm_nb = { .notifier_call = apu_pm };

static int __init apu_boot_init(void)
{
	int ret;

	pdev = platform_device_register_simple("apu-bringup", PLATFORM_DEVID_AUTO, NULL, 0);
	if (IS_ERR(pdev))
		return PTR_ERR(pdev);
	ret = dma_set_mask_and_coherent(&pdev->dev, DMA_BIT_MASK(35));
	mbox = ioremap(0x190e1000, 0x1000);
	rpc = ioremap(0x190f0000, 0x1000);
	mmu[0] = ioremap(0x19010000, 0x1000);
	mmu[1] = ioremap(0x19015000, 0x1000);
	if (ret || !mbox || !rpc || !mmu[0] || !mmu[1])
		return ret ?: -ENOMEM;
	ret = power_on();
	ret = ret ?: mmu_init();
	ret = ret ?: config_init();
	ret = ret ?: boot();
	ret = ret ?: misc_register(&apu_misc);
	if (ret)
		pr_err("apu: failed, %d\n", ret);
	register_pm_notifier(&apu_pm_nb);
	/* the buffers belong to the hardware from here on, so stay loaded */
	return 0;
}
module_init(apu_boot_init);

MODULE_DESCRIPTION("MT6897 APU bring-up");
MODULE_LICENSE("GPL");
