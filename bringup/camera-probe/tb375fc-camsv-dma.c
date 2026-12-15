// SPDX-License-Identifier: GPL-2.0-only
#include <linux/dma-mapping.h>
#include <linux/iommu.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>

#define CAMSV_RAW10_STRIDE ALIGN(DIV_ROUND_UP(4208 * 10, 8), 16)
#define CAMSV_RAW10_SIZE (CAMSV_RAW10_STRIDE * 3120)

static int camsv_dma_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct iommu_domain *domain;
	dma_addr_t dma;
	void *cpu;
	int ret;

	domain = iommu_get_domain_for_dev(dev);
	if (!domain || !iommu_is_dma_domain(domain))
		return dev_err_probe(dev, -ENODEV, "no translating DMA domain\n");
	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(34));
	if (ret)
		return ret;

	cpu = dma_alloc_coherent(dev, CAMSV_RAW10_SIZE, &dma, GFP_KERNEL);
	if (!cpu)
		return -ENOMEM;
	dev_info(dev, "RAW10 DMA allocation: stride=%u bytes=%u iova=%pad\n",
		 (unsigned int)CAMSV_RAW10_STRIDE, (unsigned int)CAMSV_RAW10_SIZE, &dma);
	dma_free_coherent(dev, CAMSV_RAW10_SIZE, cpu, dma);
	return 0;
}

static const struct of_device_id camsv_dma_matches[] = {
	{ .compatible = "lenovo,tb375fc-camsv-dma-test" },
	{ }
};

static struct platform_driver camsv_dma_driver = {
	.probe = camsv_dma_probe,
	.driver = {
		.name = "tb375fc-camsv-dma",
		.of_match_table = camsv_dma_matches,
	},
};
module_platform_driver(camsv_dma_driver);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("TB375FC CAMSV0 IOMMU and RAW10 buffer allocation test");
