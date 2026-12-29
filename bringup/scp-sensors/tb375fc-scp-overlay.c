// SPDX-License-Identifier: GPL-2.0-only
/* Adds the node of the sensor coprocessor to a running TB375FC. */
#include <linux/init.h>
#include <linux/libfdt.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/slab.h>

#include "scp-data.h"

static int overlay_id;

/* The base tree has no symbols, so the clock is named by the live phandle */
static int __init scp_overlay_init(void)
{
	struct device_node *clk;
	const __be32 *old;
	unsigned int i;
	__be32 *word;
	void *copy;
	int ret = -EINVAL;

	if (!of_machine_is_compatible("lenovo,tb375fc"))
		return -ENODEV;
	clk = of_find_node_by_path("/soc/clock-controller@1c013000");
	if (!clk || !clk->phandle) {
		of_node_put(clk);
		return -ENODEV;
	}
	copy = kmemdup(scp_dtbo, scp_dtbo_len, GFP_KERNEL);
	if (!copy) {
		of_node_put(clk);
		return -ENOMEM;
	}
	for (i = 0; i + 8 <= scp_dtbo_len; i += 4) {
		old = copy + i;
		if (old[0] == cpu_to_be32(0xffffffff) && !old[1]) {
			word = copy + i;
			*word = cpu_to_be32(clk->phandle);
			ret = 0;
			break;
		}
	}
	of_node_put(clk);
	if (!ret)
		ret = of_overlay_fdt_apply(copy, scp_dtbo_len, &overlay_id, NULL);
	if (ret && overlay_id > 0)
		of_overlay_remove(&overlay_id);
	kfree(copy);
	return ret;
}

static void __exit scp_overlay_exit(void)
{
	of_overlay_remove(&overlay_id);
}

module_init(scp_overlay_init);
module_exit(scp_overlay_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Add the TB375FC sensor coprocessor to the live device tree");
