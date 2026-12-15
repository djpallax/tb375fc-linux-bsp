// SPDX-License-Identifier: GPL-2.0-only
#include <linux/bits.h>
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pm_domain.h>
#include <linux/pm_runtime.h>
#include <linux/regmap.h>

#define CAM_GATE_STATUS 0
#define CAM_TEST_GATES (BIT(4) | BIT(9) | BIT(10))

#define CSIRX_TOP_CTRL		0x00
#define CSIRX_TOP_PHY_CTRL	0x40
#define CSIRX_TOP_SW_RESET	BIT(0)
#define CSIRX_8PIX_SHARE	BIT(16)
#define CSIRX_DPHY_ENABLE	BIT(0)
#define CSIRX_PHY_MODE_MASK	(GENMASK(9, 8) | BIT(1) | BIT(0))
#define CSIRX_PACKET_COUNT	0xdc

#define CSIRX_ANA_BANDGAP	0x00
#define CSIRX_ANA_CAL		0x20
#define CSIRX_BG_CORE		BIT(0)
#define CSIRX_BG_LPF		BIT(1)
#define CSIRX_CAL_EN		GENMASK(21, 16)

static bool camera_test_analog(struct device *dev, void __iomem *base,
			       unsigned int port)
{
	u32 bg = readl(base + CSIRX_ANA_BANDGAP);
	u32 cal = readl(base + CSIRX_ANA_CAL);
	u32 bg_off = bg & ~(CSIRX_BG_CORE | CSIRX_BG_LPF);
	u32 cal_off = cal & ~CSIRX_CAL_EN;
	u32 bg_on, cal_on, bg_restored, cal_restored;

	writel(cal_off, base + CSIRX_ANA_CAL);
	writel(bg_off, base + CSIRX_ANA_BANDGAP);
	readl(base + CSIRX_ANA_BANDGAP);
	udelay(200);
	writel(bg_off | CSIRX_BG_CORE, base + CSIRX_ANA_BANDGAP);
	readl(base + CSIRX_ANA_BANDGAP);
	udelay(30);
	writel(bg_off | CSIRX_BG_CORE | CSIRX_BG_LPF, base + CSIRX_ANA_BANDGAP);
	readl(base + CSIRX_ANA_BANDGAP);
	udelay(1);
	writel(cal_off | CSIRX_CAL_EN, base + CSIRX_ANA_CAL);
	cal_on = readl(base + CSIRX_ANA_CAL);
	udelay(1);
	bg_on = readl(base + CSIRX_ANA_BANDGAP);

	writel(cal_off, base + CSIRX_ANA_CAL);
	writel(bg_off, base + CSIRX_ANA_BANDGAP);
	readl(base + CSIRX_ANA_BANDGAP);
	udelay(200);
	writel(bg, base + CSIRX_ANA_BANDGAP);
	writel(cal, base + CSIRX_ANA_CAL);
	bg_restored = readl(base + CSIRX_ANA_BANDGAP);
	cal_restored = readl(base + CSIRX_ANA_CAL);
	dev_info(dev, "CSI%u analog bandgap=%#x calibration-enable=%#x restored=%d\n",
		 port, bg_on, cal_on, bg_restored == bg && cal_restored == cal);

	return (bg_on & (CSIRX_BG_CORE | CSIRX_BG_LPF)) ==
	       (CSIRX_BG_CORE | CSIRX_BG_LPF) &&
	       (cal_on & CSIRX_CAL_EN) == CSIRX_CAL_EN &&
	       bg_restored == bg && cal_restored == cal;
}

static int camera_test_phy_ports(struct device *dev, void __iomem *ana)
{
	static const unsigned int tops[] = { 0x4000, 0xc000 };
	int ret = 0;

	for (unsigned int port = 0; port < ARRAY_SIZE(tops); port++) {
		void __iomem *top = ana + tops[port];
		void __iomem *mac = top + 0x1000;
		u32 ctrl = readl(top + CSIRX_TOP_CTRL);
		u32 phy = readl(top + CSIRX_TOP_PHY_CTRL);
		u32 mode, packets, restored;

		/* Match the vendor reset and D-PHY selection for unsplit ports. */
		writel(ctrl | CSIRX_TOP_SW_RESET, top + CSIRX_TOP_CTRL);
		readl(top + CSIRX_TOP_CTRL);
		udelay(1);
		writel(ctrl & ~(CSIRX_TOP_SW_RESET | CSIRX_8PIX_SHARE),
		       top + CSIRX_TOP_CTRL);
		writel((phy & ~CSIRX_PHY_MODE_MASK) | CSIRX_DPHY_ENABLE,
		       top + CSIRX_TOP_PHY_CTRL);

		mode = readl(top + CSIRX_TOP_PHY_CTRL);
		if ((mode & CSIRX_PHY_MODE_MASK) == CSIRX_DPHY_ENABLE &&
		    !camera_test_analog(dev, top - 0x4000, port))
			ret = -EIO;
		packets = readl(mac + CSIRX_PACKET_COUNT);
		writel(phy, top + CSIRX_TOP_PHY_CTRL);
		writel(ctrl & ~CSIRX_TOP_SW_RESET, top + CSIRX_TOP_CTRL);
		restored = readl(top + CSIRX_TOP_PHY_CTRL);
		dev_info(dev, "CSI%u PHY_CTRL initial=%#x D-PHY=%#x restored=%#x packets=%#x\n",
			 port, phy, mode, restored, packets);
		if ((mode & CSIRX_PHY_MODE_MASK) != CSIRX_DPHY_ENABLE ||
		    restored != phy)
			ret = -EIO;
	}

	return ret;
}

static bool csi1_packets;
module_param(csi1_packets, bool, 0400);
MODULE_PARM_DESC(csi1_packets, "Arm CSI1 for a short OV13B10 packet-count trial");
static uint csi1_trim;
module_param(csi1_trim, uint, 0400);
MODULE_PARM_DESC(csi1_trim, "CSI1 termination trim word read from board NVMEM");


struct csi1_register {
	u32 offset;
	u32 mask;
	u32 value;
};

static int camera_count_csi1(struct device *dev, void __iomem *ana)
{
	/* Offsets relative to ANA-RX. CSI1 is the unsplit four-lane port. */
	const u32 analog_mode = BIT(20) | GENMASK(14, 12) | GENMASK(10, 8);
	const u32 equalizer = GENMASK(15, 8) | GENMASK(6, 0);
	const u32 termination = GENMASK(12, 8) | GENMASK(4, 0);
	const struct csi1_register config[] = {
		{ 0xc040, CSIRX_PHY_MODE_MASK, CSIRX_DPHY_ENABLE },
		{ 0x8000, analog_mode | GENMASK(1, 0), BIT(14) | GENMASK(10, 8) },
		{ 0x9000, analog_mode | GENMASK(1, 0), GENMASK(10, 8) },
		{ 0x8014, equalizer, 0x177 },
		{ 0x9014, equalizer, 0x177 },
		{ 0x80f4, U32_MAX, 0x04340244 },
		{ 0x8100, BIT(8) | BIT(0), BIT(8) | BIT(0) },
		{ 0x9100, BIT(8) | BIT(0), BIT(8) | BIT(0) },
		{ 0x8020, CSIRX_CAL_EN, 0 },
		{ 0x9020, CSIRX_CAL_EN, 0 },
		{ 0xa004, BIT(31) | 0x777777, BIT(31) | 0x403102 },
		{ 0xa010, GENMASK(23, 16), 40 << 16 },
		{ 0xa020, GENMASK(25, 8) | BIT(29), (40 << 18) | (64 << 8) | BIT(29) },
		{ 0xa024, GENMASK(25, 8) | BIT(29), (40 << 18) | (64 << 8) | BIT(29) },
		{ 0xa028, GENMASK(25, 8) | BIT(29), (40 << 18) | (64 << 8) | BIT(29) },
		{ 0xa02c, GENMASK(25, 8) | BIT(29), (40 << 18) | (64 << 8) | BIT(29) },
		{ 0xa0f0, U32_MAX, 0xf1 },
		{ 0xa180, BIT(3), BIT(3) },
		{ 0xa000, GENMASK(11, 8) | GENMASK(1, 0), GENMASK(11, 8) | BIT(0) },
		{ 0xd004, GENMASK(9, 7) | GENMASK(5, 4) | GENMASK(2, 0),
			  BIT(7) | GENMASK(5, 4) | GENMASK(2, 1) },
		/* D-PHY header defaults and merge measured on this tablet in Lineage. */
		{ 0xd008, GENMASK(10, 0), 0 },
		{ 0xd010, GENMASK(31, 11) | GENMASK(9, 8) | GENMASK(4, 0),
			  BIT(8) | 31 },
		{ 0xd000, GENMASK(3, 0), GENMASK(3, 0) },
		{ 0xd0e0, BIT(17), BIT(17) },
	};
	u32 saved[ARRAY_SIZE(config)];
	u32 trim_saved[6];
	u32 start, last, irq_before, irq, changed = 0;
	u32 top = readl(ana + 0xc000);
	unsigned int i;

	writel(top | CSIRX_TOP_SW_RESET, ana + 0xc000);
	readl(ana + 0xc000);
	udelay(1);
	writel(top & ~(CSIRX_TOP_SW_RESET | CSIRX_8PIX_SHARE), ana + 0xc000);

	for (i = 0; i < ARRAY_SIZE(config); i++) {
		const struct csi1_register *reg = &config[i];

		saved[i] = readl(ana + reg->offset);
		writel((saved[i] & ~reg->mask) | reg->value, ana + reg->offset);
	}
	if (csi1_trim) {
		for (i = 0; i < ARRAY_SIZE(trim_saved); i++) {
			void __iomem *pad = ana + 0x8008 + (i / 3) * 0x1000 + (i % 3) * 4;
			u32 code = (csi1_trim >> (27 - i * 5)) & 0x1f;

			trim_saved[i] = readl(pad);
			writel((trim_saved[i] & ~termination) | (code << 8) | code, pad);
		}
	}
	udelay(200);
	for (i = 0; i < 2; i++) {
		void __iomem *bank = ana + 0x8000 + i * 0x1000;
		u32 bg = readl(bank + CSIRX_ANA_BANDGAP);

		writel(bg | CSIRX_BG_CORE, bank + CSIRX_ANA_BANDGAP);
		readl(bank + CSIRX_ANA_BANDGAP);
		udelay(30);
		writel(bg | CSIRX_BG_CORE | CSIRX_BG_LPF, bank + CSIRX_ANA_BANDGAP);
		readl(bank + CSIRX_ANA_BANDGAP);
		udelay(1);
		writel(readl(bank + CSIRX_ANA_CAL) | CSIRX_CAL_EN, bank + CSIRX_ANA_CAL);
	}

	/* IRQ_STATUS is write-one-to-clear in the vendor diagnostic. */
	writel(0xffffffff, ana + 0xd0c8);
	start = readl(ana + 0xd0dc);
	irq_before = readl(ana + 0xd0c8);
	last = start;
	dev_info(dev, "CSI1 packet window ready: initial=%#x, settle=40 trail=64 merge=%#x ana=%#x spare=%#x\n",
		 start, readl(ana + 0xd010), readl(ana + 0x80f4),
		 readl(ana + 0xa0f0));
	for (i = 0; i < 150; i++) {
		u32 next;

		usleep_range(18000, 22000);
		next = readl(ana + 0xd0dc);
		changed += next != last;
		last = next;
	}
	irq = readl(ana + 0xd0c8);
	dev_info(dev, "CSI1 packets initial=%#x final=%#x changes=%u irq=%#x->%#x\n",
		 start, last, changed, irq_before, irq);
	if (csi1_trim)
		for (i = 0; i < ARRAY_SIZE(trim_saved); i++)
			writel(trim_saved[i], ana + 0x8008 + (i / 3) * 0x1000 + (i % 3) * 4);
	for (i = ARRAY_SIZE(config); i > 0; i--)
		writel(saved[i - 1], ana + config[i - 1].offset);
	writel(top & ~CSIRX_TOP_SW_RESET, ana + 0xc000);
	readl(ana + 0xc000);

	return 0;
}

static int camera_probe_camsv(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	void __iomem *core, *wdma;
	u32 done, reset, base_lo, base_hi;

	core = devm_platform_ioremap_resource_byname(pdev, "camsv-core");
	if (IS_ERR(core))
		return PTR_ERR(core);
	wdma = devm_platform_ioremap_resource_byname(pdev, "camsv-wdma");
	if (IS_ERR(wdma))
		return PTR_ERR(wdma);

	/* Read-only check. No route, output address or command queue is programmed. */
	done = readl(core + 0x348);
	reset = readl(wdma + 0x20);
	base_lo = readl(wdma + 0x200);
	base_hi = readl(wdma + 0x204);
	dev_info(dev, "CAMSV0 idle: done=%#x WDMA reset=%#x IMG1=%#x:%08x\n",
		 done, reset, base_hi, base_lo);
	return 0;
}

static int camera_power_test(struct platform_device *pdev)
{
	static const char * const names[] = { "cam-main", "csi-rx" };
	const struct dev_pm_domain_attach_data domains = {
		.pd_names = names,
		.num_pd_names = ARRAY_SIZE(names),
		.pd_flags = PD_FLAG_NO_DEV_LINK,
	};
	struct device *dev = &pdev->dev;
	struct dev_pm_domain_list *pd;
	struct clk_bulk_data *clks;
	struct regmap *cam;
	void __iomem *ana;
	unsigned int on, off;
	int count, powered, ret, err;

	cam = syscon_regmap_lookup_by_phandle(dev->of_node, "lenovo,camsys");
	if (IS_ERR(cam))
		return dev_err_probe(dev, PTR_ERR(cam), "missing CAMSYS regmap\n");
	ana = devm_platform_ioremap_resource_byname(pdev, "ana-rx");
	if (IS_ERR(ana))
		return PTR_ERR(ana);
	count = devm_clk_bulk_get_all(dev, &clks);
	if (count <= 0)
		return dev_err_probe(dev, count ?: -EINVAL, "missing SENINF clocks\n");

	ret = dev_pm_domain_attach_list(dev, &domains, &pd);
	if (ret < 0)
		return dev_err_probe(dev, ret, "cannot attach camera domains\n");
	if (ret != ARRAY_SIZE(names)) {
		if (ret)
			dev_pm_domain_detach_list(pd);
		return -ENODEV;
	}

	for (powered = 0; powered < ARRAY_SIZE(names); powered++) {
		ret = pm_runtime_resume_and_get(pd->pd_devs[powered]);
		if (ret < 0) {
			dev_err(dev, "cannot power %s: %d\n", names[powered], ret);
			goto suspend_domains;
		}
		dev_info(dev, "%s resumed\n", names[powered]);
	}

	ret = clk_bulk_prepare_enable(count, clks);
	if (ret)
		goto suspend_domains;
	ret = regmap_read(cam, CAM_GATE_STATUS, &on);
	if (!ret && !(on & CAM_TEST_GATES)) {
		if (platform_get_resource_byname(pdev, IORESOURCE_MEM, "camsv-core"))
			ret = camera_probe_camsv(pdev);
		if (!ret)
			ret = csi1_packets ? camera_count_csi1(dev, ana) :
					      camera_test_phy_ports(dev, ana);
	}
	clk_bulk_disable_unprepare(count, clks);
	if (ret)
		goto suspend_domains;
	ret = regmap_read(cam, CAM_GATE_STATUS, &off);
	if (ret)
		goto suspend_domains;

	dev_info(dev, "gate status before domain suspend: on=%#08x off=%#08x mask=%#x\n",
		 on, off, (unsigned int)CAM_TEST_GATES);
	if ((on & CAM_TEST_GATES) || (off & CAM_TEST_GATES) != CAM_TEST_GATES)
		ret = -EIO;

suspend_domains:
	while (powered > 0) {
		powered--;
		err = pm_runtime_put_sync_suspend(pd->pd_devs[powered]);
		if (err < 0) {
			dev_err(dev, "cannot suspend %s: %d\n", names[powered], err);
			if (!ret)
				ret = err;
		} else {
			dev_info(dev, "%s runtime suspended\n", names[powered]);
		}
	}
	dev_pm_domain_detach_list(pd);
	return ret;
}

static const struct of_device_id camera_power_matches[] = {
	{ .compatible = "lenovo,tb375fc-camera-power-test" },
	{ }
};

/* The power cycle is explicit; don't autoload on boot. */
static struct platform_driver camera_power_driver = {
	.probe = camera_power_test,
	.driver = {
		.name = "tb375fc-camera-power",
		.of_match_table = camera_power_matches,
	},
};
module_platform_driver(camera_power_driver);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("TB375FC camera domain and clock-gate hardware test");
