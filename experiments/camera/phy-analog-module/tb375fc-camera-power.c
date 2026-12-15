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
	if (!ret && !(on & CAM_TEST_GATES))
		ret = camera_test_phy_ports(dev, ana);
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
