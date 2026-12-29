// SPDX-License-Identifier: GPL-2.0-only
/*
 * Bring-up probe for the TB375FC sensor coprocessor (SCP). Do not autoload.
 *
 * LK loads and verifies the firmware and leaves the core in reset. With
 * start=0 this only reads state. With start=1 it does what the Lenovo driver
 * does on its first start: SCP clock at 26 MHz, a resource request, and the
 * secure call that releases core 0. It then watches the core and mailboxes.
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/arm-smccc.h>
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_clk.h>
#include <linux/clk-provider.h>
#include <dt-bindings/clock/mediatek,mt6897-clock.h>

#define SCP_SRAM		0x1c400000
#define SCP_CFG			0x1cb24000
#define SCP_CORE0		0x1cb30000
#define SCP_MBOX(n)		(0x1cbfb000 + (n) * 0x1000)
#define SCP_MBOX_COUNT		5
#define SCP_MBOX_CLR		0x10c	/* reads as pending, from the SCP */
#define SCP_MBOX_WORDS		64

#define CORE_WDT_IRQ		0x30
#define CORE_WDT_CFG		0x34
#define CORE_GPR0		0x40
#define CORE_STATUS		0x70
#define CORE_PC			0x80
#define CORE_LR			0x84
#define CORE_SP			0x88
#define CORE_H1_PC		0x160

#define SIP_SCP_CONTROL		0xc2000528
#define SCP_OP_RESET_RELEASE	3
#define SIP_SCP_DVFS		0xc2000232
#define SCP_DVFS_RESOURCE	1

static bool start;
module_param(start, bool, 0444);
MODULE_PARM_DESC(start, "release the SCP from reset instead of only reading it");

static void __iomem *sram, *cfg, *core, *mbox[SCP_MBOX_COUNT];

static long scp_smc(u32 function, u32 op, u32 arg)
{
	struct arm_smccc_res res;

	arm_smccc_smc(function, op, arg, 0, 0, 0, 0, 0, &res);
	pr_info("secure call %#x(%u, %u) = %ld\n", function, op, arg, (long)res.a0);
	return (long)res.a0;
}

static void scp_dump_core(const char *when)
{
	int i;

	pr_info("%s: status %#x pc %#x lr %#x sp %#x h1pc %#x wdt irq %#x cfg %#x\n",
		when, readl(core + CORE_STATUS), readl(core + CORE_PC),
		readl(core + CORE_LR), readl(core + CORE_SP),
		readl(core + CORE_H1_PC), readl(core + CORE_WDT_IRQ),
		readl(core + CORE_WDT_CFG));
	for (i = 0; i < 8; i += 4)
		pr_info("%s: gpr%d %08x %08x %08x %08x\n", when, i,
			readl(core + CORE_GPR0 + i * 4),
			readl(core + CORE_GPR0 + i * 4 + 4),
			readl(core + CORE_GPR0 + i * 4 + 8),
			readl(core + CORE_GPR0 + i * 4 + 12));
}

static void scp_dump_mbox(const char *when)
{
	u32 words[SCP_MBOX_WORDS];
	int i, j;

	for (i = 0; i < SCP_MBOX_COUNT; i++) {
		bool used = false;

		for (j = 0; j < SCP_MBOX_WORDS; j++) {
			words[j] = readl(mbox[i] + j * 4);
			used |= words[j];
		}
		pr_info("%s: mailbox %d pending %#x\n", when, i,
			readl(mbox[i] + SCP_MBOX_CLR));
		if (used)
			print_hex_dump(KERN_INFO, KBUILD_MODNAME ":   ", DUMP_PREFIX_OFFSET,
				       32, 4, words, sizeof(words), false);
	}
}

static int scp_clock_26m(void)
{
	struct of_phandle_args spec = { .args_count = 1, .args = { CLK_VLP_SCP } };
	struct clk *clk;
	int ret;

	spec.np = of_find_compatible_node(NULL, NULL, "mediatek,mt6897-vlpckgen");
	if (!spec.np)
		return -ENODEV;
	clk = of_clk_get_from_provider(&spec);
	of_node_put(spec.np);
	if (IS_ERR(clk))
		return PTR_ERR(clk);
	pr_info("clock at %lu Hz\n", clk_get_rate(clk));
	if (clk_get_rate(clk) != 26000000) {
		clk_put(clk);
		return -EINVAL;
	}
	/* Kept on: gating it later would stop a running core. */
	ret = clk_prepare_enable(clk);
	if (ret)
		clk_put(clk);
	return ret;
}

static void scp_watch(void)
{
	u32 pc, last = readl(core + CORE_PC), seen[SCP_MBOX_COUNT] = {};
	unsigned int ms, moves = 0;
	int i;

	for (ms = 0; ms < 2500; ms++) {
		usleep_range(1000, 1200);
		pc = readl(core + CORE_PC);
		if (pc != last) {
			if (moves++ < 12)
				pr_info("%u ms: pc %#x status %#x\n", ms, pc,
					readl(core + CORE_STATUS));
			last = pc;
		}
		for (i = 0; i < SCP_MBOX_COUNT; i++) {
			u32 now = readl(mbox[i] + SCP_MBOX_CLR);

			if (now & ~seen[i])
				pr_info("%u ms: mailbox %d raised %#x\n", ms, i, now & ~seen[i]);
			seen[i] |= now;
		}
		if (readl(core + CORE_WDT_IRQ)) {
			pr_warn("%u ms: watchdog fired\n", ms);
			break;
		}
	}
	pr_info("the pc changed in %u samples of %u\n", moves, ms);
}

static void scp_unmap(void)
{
	int i;

	for (i = 0; i < SCP_MBOX_COUNT; i++)
		if (mbox[i])
			iounmap(mbox[i]);
	if (core)
		iounmap(core);
	if (cfg)
		iounmap(cfg);
	if (sram)
		iounmap(sram);
}

static int __init scp_probe_init(void)
{
	int i, ret;

	if (!of_machine_is_compatible("lenovo,tb375fc"))
		return -ENODEV;
	sram = ioremap(SCP_SRAM, 0x1000);
	cfg = ioremap(SCP_CFG, 0x1000);
	core = ioremap(SCP_CORE0, 0x1000);
	for (i = 0, ret = 0; i < SCP_MBOX_COUNT; i++) {
		mbox[i] = ioremap(SCP_MBOX(i), 0x200);
		if (!mbox[i])
			ret = -ENOMEM;
	}
	if (ret || !sram || !cfg || !core) {
		scp_unmap();
		return -ENOMEM;
	}

	pr_info("reading core registers\n");
	scp_dump_core("before");
	pr_info("reading the firmware table\n");
	for (i = 0; i < 0x40; i += 16)
		pr_info("sram+%#04x: %08x %08x %08x %08x\n", i, readl(sram + i),
			readl(sram + i + 4), readl(sram + i + 8), readl(sram + i + 12));
	pr_info("reading mailboxes\n");
	scp_dump_mbox("before");
	if (!start)
		return 0;

	/* 0: hart status of a core that already runs would be non-reset; refuse. */
	if (readl(core + CORE_PC)) {
		pr_err("the core already has a program counter, not releasing it\n");
		return 0;
	}
	pr_info("releasing the SCP\n");
	ret = scp_clock_26m();
	if (ret) {
		pr_err("clock: %d\n", ret);
		return 0;
	}
	if (scp_smc(SIP_SCP_DVFS, SCP_DVFS_RESOURCE, 1))
		return 0;
	if (scp_smc(SIP_SCP_CONTROL, SCP_OP_RESET_RELEASE, 0))
		return 0;
	scp_watch();
	scp_dump_core("after");
	scp_dump_mbox("after");
	return 0;
}

static void __exit scp_probe_exit(void)
{
	scp_unmap();
}

module_init(scp_probe_init);
module_exit(scp_probe_exit);
MODULE_DESCRIPTION("TB375FC SCP bring-up probe");
MODULE_LICENSE("GPL");
