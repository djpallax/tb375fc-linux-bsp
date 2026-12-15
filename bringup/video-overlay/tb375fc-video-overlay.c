// SPDX-License-Identifier: GPL-2.0-only
#include <linux/init.h>
#include <linux/module.h>
#include <linux/of.h>

#include "video-data.h"

static int __init tb375fc_video_enable(void)
{
	int overlay_id = 0;
	int ret;

	if (!of_machine_is_compatible("lenovo,tb375fc"))
		return -ENODEV;

	ret = of_overlay_fdt_apply(video_dtbo, video_dtbo_len, &overlay_id, NULL);
	if (ret && overlay_id > 0)
		of_overlay_remove(&overlay_id);

	return ret;
}

module_init(tb375fc_video_enable);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Enable TB375FC video hardware after the display is initialized");
