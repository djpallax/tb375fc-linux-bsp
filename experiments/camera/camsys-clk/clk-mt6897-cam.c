// SPDX-License-Identifier: GPL-2.0-only
#include <dt-bindings/clock/mediatek,mt6897-clock.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>

#include "clk-gate.h"
#include "clk-mtk.h"

static const struct mtk_gate_regs cam_main_cg_regs = {
	.sta_ofs = 0x0,
	.set_ofs = 0x4,
	.clr_ofs = 0x8,
};

/* CAM_MAIN must be powered by the consumer before its gates are touched. */
#define GATE_CAM_MAIN(_id, _name, _parent, _bit) \
	GATE_MTK(_id, _name, _parent, &cam_main_cg_regs, _bit, \
		 &mtk_clk_gate_ops_setclr_no_status)

static const struct mtk_gate cam_main_clks[] = {
	GATE_CAM_MAIN(CLK_CAM_MAIN_CAM, "cam_main_cam", "cam", 4),
	GATE_CAM_MAIN(CLK_CAM_MAIN_CAMTG, "cam_main_camtg", "camtm", 9),
	GATE_CAM_MAIN(CLK_CAM_MAIN_SENINF, "cam_main_seninf", "cam", 10),
};

static const struct mtk_clk_desc cam_main_desc = {
	.clks = cam_main_clks,
	.num_clks = ARRAY_SIZE(cam_main_clks),
};

static const struct of_device_id mt6897_cam_match[] = {
	{ .compatible = "mediatek,mt6897-camsys-main", .data = &cam_main_desc },
	{ }
};
MODULE_DEVICE_TABLE(of, mt6897_cam_match);

static struct platform_driver mt6897_cam_driver = {
	.probe = mtk_clk_simple_probe,
	.remove = mtk_clk_simple_remove,
	.driver = {
		.name = "clk-mt6897-cam",
		.of_match_table = mt6897_cam_match,
	},
};
module_platform_driver(mt6897_cam_driver);

MODULE_DESCRIPTION("MediaTek MT6897 camera main clocks");
MODULE_LICENSE("GPL");
