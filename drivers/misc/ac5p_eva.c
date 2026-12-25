// SPDX-License-Identifier: GPL-2.0-only
/*
 * AC5P EVA (Computer Vision Processor) mainline bringup driver.
 * Ported from Qualcomm Kalama/SM8550 eva-kernel (qcom,msm-cvp @ 0x0ab00000).
 */

#include <linux/clk.h>
#include <linux/firmware.h>
#include <linux/io.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/platform_device.h>
#include <linux/pm_domain.h>
#include <linux/pm_runtime.h>
#include <linux/reset.h>
#include <linux/firmware/qcom/qcom_scm.h>
#include <linux/soc/qcom/mdt_loader.h>

#define AC5P_EVA_FW_NAME "qcom/sm8550/dji/evass.mbn"
#define AC5P_EVA_PAS_ID  26

struct ac5p_eva {
	struct device *dev;
	void __iomem *base;
	struct clk_bulk_data *clks;
	int num_clks;
	phys_addr_t mem_phys;
	size_t mem_size;
	void *mem_virt;
	bool fw_loaded;
	struct dev_pm_domain_list *pds;
	struct miscdevice misc;
};

static int ac5p_eva_load_fw(struct ac5p_eva *eva)
{
	const struct firmware *fw;
	int ret;

	if (!eva->mem_virt || !eva->mem_size)
		return -ENODEV;

	ret = request_firmware(&fw, AC5P_EVA_FW_NAME, eva->dev);
	if (ret) {
		dev_err(eva->dev, "request_firmware(%s) failed: %d\n",
			AC5P_EVA_FW_NAME, ret);
		return ret;
	}

	dev_info(eva->dev, "HW regs: +0x0=0x%08x +0x4=0x%08x +0x8=0x%08x\n",
		 readl(eva->base + 0x0), readl(eva->base + 0x4), readl(eva->base + 0x8));

	ret = qcom_mdt_load(eva->dev, fw, AC5P_EVA_FW_NAME, AC5P_EVA_PAS_ID,
			    eva->mem_virt, eva->mem_phys,
			    eva->mem_size, NULL);
	release_firmware(fw);
	if (ret) {
		dev_err(eva->dev, "qcom_mdt_load(pas=%d) failed: %d\n",
			AC5P_EVA_PAS_ID, ret);
		return ret;
	}

	ret = qcom_scm_pas_auth_and_reset(AC5P_EVA_PAS_ID);
	if (ret) {
		dev_err(eva->dev, "qcom_scm_pas_auth_and_reset(%d) failed: %d\n",
			AC5P_EVA_PAS_ID, ret);
		return ret;
	}

	eva->fw_loaded = true;
	dev_info(eva->dev, "authenticated & started %s (pas=%d) at %pa\n",
		 AC5P_EVA_FW_NAME, AC5P_EVA_PAS_ID, &eva->mem_phys);
	return 0;
}

static int ac5p_eva_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *mem_np;
	struct resource r;
	struct ac5p_eva *eva;
	int ret;

	eva = devm_kzalloc(dev, sizeof(*eva), GFP_KERNEL);
	if (!eva)
		return -ENOMEM;

	eva->dev = dev;
	platform_set_drvdata(pdev, eva);

	eva->base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(eva->base))
		return PTR_ERR(eva->base);

	eva->num_clks = devm_clk_bulk_get_all(dev, &eva->clks);
	if (eva->num_clks < 0)
		return dev_err_probe(dev, eva->num_clks, "failed to get clocks\n");

	mem_np = of_parse_phandle(dev->of_node, "memory-region", 0);
	if (mem_np) {
		ret = of_address_to_resource(mem_np, 0, &r);
		of_node_put(mem_np);
		if (!ret) {
			eva->mem_phys = r.start;
			eva->mem_size = resource_size(&r);
			eva->mem_virt = devm_memremap(dev, eva->mem_phys,
						      eva->mem_size, MEMREMAP_WC);
			if (IS_ERR(eva->mem_virt))
				return PTR_ERR(eva->mem_virt);
		}
	}

	ret = dev_pm_domain_attach_list(dev, NULL, &eva->pds);
	if (ret < 0)
		return dev_err_probe(dev, ret, "dev_pm_domain_attach_list failed\n");

	pm_runtime_enable(dev);
	ret = pm_runtime_resume_and_get(dev);
	if (ret < 0) {
		pm_runtime_disable(dev);
		return dev_err_probe(dev, ret, "pm_runtime_resume_and_get failed\n");
	}

	struct reset_control *resets;

	resets = devm_reset_control_array_get_optional_exclusive(dev);
	if (!IS_ERR(resets) && resets)
		reset_control_deassert(resets);

	for (int i = 0; i < eva->num_clks; i++) {
		if (!strcmp(eva->clks[i].id, "core") || !strcmp(eva->clks[i].id, "cvp"))
			clk_set_rate(eva->clks[i].clk, 240000000);
		ret = clk_prepare_enable(eva->clks[i].clk);
		if (ret)
			dev_warn(dev, "clk[%d] (%s) prepare_enable failed: %d (continuing)\n",
				 i, eva->clks[i].id, ret);
	}

	ac5p_eva_load_fw(eva);

	eva->misc.minor = MISC_DYNAMIC_MINOR;
	eva->misc.name = "ac5p_eva";
	ret = misc_register(&eva->misc);
	if (ret) {
		clk_bulk_disable_unprepare(eva->num_clks, eva->clks);
		pm_runtime_put_sync(dev);
		pm_runtime_disable(dev);
		return ret;
	}

	dev_info(dev, "AC5P EVA probed (clks=%d, fw=%d)\n",
		 eva->num_clks, eva->fw_loaded);
	return 0;
}

static void ac5p_eva_remove(struct platform_device *pdev)
{
	struct ac5p_eva *eva = platform_get_drvdata(pdev);

	misc_deregister(&eva->misc);
	clk_bulk_disable_unprepare(eva->num_clks, eva->clks);
	pm_runtime_put_sync(&pdev->dev);
	pm_runtime_disable(&pdev->dev);
	dev_pm_domain_detach_list(eva->pds);
}

static const struct of_device_id ac5p_eva_of_match[] = {
	{ .compatible = "qcom,ac5p-eva" },
	{ }
};
MODULE_DEVICE_TABLE(of, ac5p_eva_of_match);

static struct platform_driver ac5p_eva_driver = {
	.probe = ac5p_eva_probe,
	.remove = ac5p_eva_remove,
	.driver = {
		.name = "ac5p-eva",
		.of_match_table = ac5p_eva_of_match,
	},
};
module_platform_driver(ac5p_eva_driver);

MODULE_DESCRIPTION("AC5P EVA (CVP) mainline bringup driver");
MODULE_LICENSE("GPL");
