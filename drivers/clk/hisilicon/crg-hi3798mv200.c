// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Hi3798MV200 Clock and Reset Generator Driver
 *
 * MV200 eMMC and GMAC register layout and mode tables checked against vendor 4.4.
 *
 * Copyright (c) 2016 HiSilicon Technologies Co., Ltd.
 */

#include <dt-bindings/clock/hi3798mv200-clock.h>
#include <linux/clk-provider.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include "clk.h"
#include "crg.h"
#include "reset.h"

/* eMMC, GMAC and FEMAC outputs; other MV200 CRG outputs are not yet ported. */
#define HI3798MV200_CRG_NR_CLKS 128
#define MV200_FIXED_25M 64
#define MV200_FIXED_50M 65
#define MV200_FIXED_100M 66
#define MV200_FIXED_150M 67
#define MV200_FIXED_200M 68
#define MV200_FIXED_12M5 69
#define MV200_FIXED_75M 70
#define MV200_FIXED_168M75 71
#define MV200_MMC_MUX 72
#define MV200_SD_MUX 73

static const struct hisi_fixed_rate_clock hi3798mv200_fixed_rate_clks[] = {
	{ MV200_FIXED_25M, "mv200_25m", NULL, 0, 25000000 },
	{ MV200_FIXED_50M, "mv200_50m", NULL, 0, 50000000 },
	{ MV200_FIXED_100M, "mv200_100m", NULL, 0, 100000000 },
	{ MV200_FIXED_150M, "mv200_150m", NULL, 0, 150000000 },
	{ MV200_FIXED_200M, "mv200_200m", NULL, 0, 200000000 },
	{ MV200_FIXED_12M5, "mv200_12m5", NULL, 0, 12500000 },
	{ MV200_FIXED_75M, "mv200_75m", NULL, 0, 75000000 },
	{ MV200_FIXED_168M75, "mv200_168m75", NULL, 0, 168750000 },
};

/* PERI_CRG40[19] selects the source table. Preserve the firmware's mode. */
static const char *const mmc_mode0_parents[] = {
	"mv200_100m", "mv200_50m", "mv200_25m", "mv200_200m", "mv200_150m"
};
static const u32 mmc_mode0_table[] = { 0, 1, 2, 3, 6 };
static const char *const mmc_mode1_parents[] = {
	"mv200_50m", "mv200_25m", "mv200_12m5", "mv200_100m",
	"mv200_150m", "mv200_168m75", "mv200_75m"
};
static const u32 mmc_mode1_table[] = { 0, 1, 2, 3, 4, 5, 6 };
static const char *const sd_parents[] = {
	"mv200_100m", "mv200_50m", "mv200_150m", "mv200_25m"
};
static const u32 sd_table[] = { 0, 1, 2, 3 };
static struct hisi_mux_clock hi3798mv200_mux_clks[] = {
	{ MV200_SD_MUX, "mv200_sd_mux", sd_parents, ARRAY_SIZE(sd_parents),
	  CLK_SET_RATE_PARENT, 0x9c, 8, 3, CLK_MUX_ROUND_CLOSEST, sd_table },
	{ MV200_MMC_MUX, "mv200_mmc_mux", mmc_mode0_parents,
	  ARRAY_SIZE(mmc_mode0_parents), CLK_SET_RATE_PARENT,
	  0xa0, 8, 3, CLK_MUX_ROUND_CLOSEST, mmc_mode0_table },
};
static u32 mmc_phase_regvals[] = { 0, 1, 2, 3, 4, 5, 6, 7 };
static u32 mmc_phase_degrees[] = { 0, 45, 90, 135, 180, 225, 270, 315 };
static struct hisi_phase_clock hi3798mv200_phase_clks[] = {
	{ HI3798MV200_SD_SAMPLE_CLK, "mv200_sd_sample", "mv200_sd_ciu",
	  CLK_SET_RATE_PARENT, 0x9c, 12, 3, mmc_phase_degrees,
	  mmc_phase_regvals, ARRAY_SIZE(mmc_phase_regvals) },
	{ HI3798MV200_SD_DRV_CLK, "mv200_sd_drive", "mv200_sd_ciu",
	  CLK_SET_RATE_PARENT, 0x9c, 16, 3, mmc_phase_degrees,
	  mmc_phase_regvals, ARRAY_SIZE(mmc_phase_regvals) },
	{ HISTB_MMC_SAMPLE_CLK, "mv200_mmc_sample", "mv200_mmc_ciu",
	  CLK_SET_RATE_PARENT, 0xa0, 12, 3, mmc_phase_degrees,
	  mmc_phase_regvals, ARRAY_SIZE(mmc_phase_regvals) },
	{ HISTB_MMC_DRV_CLK, "mv200_mmc_drive", "mv200_mmc_ciu",
	  CLK_SET_RATE_PARENT, 0xa0, 16, 3, mmc_phase_degrees,
	  mmc_phase_regvals, ARRAY_SIZE(mmc_phase_regvals) },
};
static const struct hisi_gate_clock hi3798mv200_gate_clks[] = {
	{ HI3798MV200_SD_BIU_CLK, "mv200_sd_biu", "mv200_200m",
	  CLK_SET_RATE_PARENT, 0x9c, 0, 0 },
	{ HI3798MV200_SD_CIU_CLK, "mv200_sd_ciu", "mv200_sd_mux",
	  CLK_SET_RATE_PARENT, 0x9c, 1, 0 },
	/* Switch fabric bus/core and internal FEPHY, verified with vendor 4.4. */
	{ HI3798MV200_FEMAC_BUS_CLK, "mv200_femac_bus", "mv200_100m", 0, 0xd0, 0, 0 },
	{ HI3798MV200_FEMAC_CLK, "mv200_femac", "mv200_femac_bus", 0, 0xd0, 1, 0 },
	{ HI3798MV200_FEPHY_CLK, "mv200_fephy", "mv200_25m", 0, 0x388, 0, 0 },
	/* MV200 PERI_CRG51 differs from CV200: MAC bit1, interface bit3. */
	{ HISTB_ETH0_MAC_CLK, "mv200_gmac", "mv200_200m",
	  0, 0xcc, 1, 0 },
	{ HISTB_ETH0_MACIF_CLK, "mv200_gmac_if", NULL,
	  0, 0xcc, 3, 0 },
	{ HISTB_MMC_BIU_CLK, "mv200_mmc_biu", "mv200_200m",
	  CLK_SET_RATE_PARENT, 0xa0, 0, 0 },
	{ HISTB_MMC_CIU_CLK, "mv200_mmc_ciu", "mv200_mmc_mux",
	  CLK_SET_RATE_PARENT, 0xa0, 1, 0 },
};

static struct hisi_clock_data *hi3798mv200_clk_register(
				struct platform_device *pdev)
{
	struct hisi_clock_data *clk_data;
	int ret, i;

	clk_data = hisi_clk_alloc(pdev, HI3798MV200_CRG_NR_CLKS);
	if (!clk_data)
		return ERR_PTR(-ENOMEM);

	for (i = 0; i < clk_data->clk_data.clk_num; i++)
		clk_data->clk_data.clks[i] = ERR_PTR(-ENOENT);

	if (readl(clk_data->base + 0xa0) & BIT(19)) {
		hi3798mv200_mux_clks[1].parent_names = mmc_mode1_parents;
		hi3798mv200_mux_clks[1].num_parents = ARRAY_SIZE(mmc_mode1_parents);
		hi3798mv200_mux_clks[1].table = mmc_mode1_table;
	}

	/* hisi_phase_clock is resource managed */
	ret = hisi_clk_register_phase(&pdev->dev,
				hi3798mv200_phase_clks,
				ARRAY_SIZE(hi3798mv200_phase_clks),
				clk_data);
	if (ret)
		return ERR_PTR(ret);

	ret = hisi_clk_register_fixed_rate(hi3798mv200_fixed_rate_clks,
				     ARRAY_SIZE(hi3798mv200_fixed_rate_clks),
				     clk_data);
	if (ret)
		return ERR_PTR(ret);

	ret = hisi_clk_register_mux(hi3798mv200_mux_clks,
				ARRAY_SIZE(hi3798mv200_mux_clks),
				clk_data);
	if (ret)
		goto unregister_fixed_rate;

	ret = hisi_clk_register_gate(hi3798mv200_gate_clks,
				ARRAY_SIZE(hi3798mv200_gate_clks),
				clk_data);
	if (ret)
		goto unregister_mux;

	ret = of_clk_add_provider(pdev->dev.of_node,
			of_clk_src_onecell_get, &clk_data->clk_data);
	if (ret)
		goto unregister_gate;

	return clk_data;

unregister_gate:
	hisi_clk_unregister_gate(hi3798mv200_gate_clks,
				ARRAY_SIZE(hi3798mv200_gate_clks),
				clk_data);
unregister_mux:
	hisi_clk_unregister_mux(hi3798mv200_mux_clks,
				ARRAY_SIZE(hi3798mv200_mux_clks),
				clk_data);
unregister_fixed_rate:
	hisi_clk_unregister_fixed_rate(hi3798mv200_fixed_rate_clks,
				ARRAY_SIZE(hi3798mv200_fixed_rate_clks),
				clk_data);
	return ERR_PTR(ret);
}

static void hi3798mv200_clk_unregister(struct platform_device *pdev)
{
	struct hisi_crg_dev *crg = platform_get_drvdata(pdev);

	of_clk_del_provider(pdev->dev.of_node);

	hisi_clk_unregister_gate(hi3798mv200_gate_clks,
				ARRAY_SIZE(hi3798mv200_gate_clks),
				crg->clk_data);
	hisi_clk_unregister_mux(hi3798mv200_mux_clks,
				ARRAY_SIZE(hi3798mv200_mux_clks),
				crg->clk_data);
	hisi_clk_unregister_fixed_rate(hi3798mv200_fixed_rate_clks,
				ARRAY_SIZE(hi3798mv200_fixed_rate_clks),
				crg->clk_data);
}

static const struct hisi_crg_funcs hi3798mv200_crg_funcs = {
	.register_clks = hi3798mv200_clk_register,
	.unregister_clks = hi3798mv200_clk_unregister,
};

static const struct of_device_id hi3798mv200_crg_match_table[] = {
	{ .compatible = "hisilicon,hi3798mv200-crg",
		.data = &hi3798mv200_crg_funcs },
	{ }
};
MODULE_DEVICE_TABLE(of, hi3798mv200_crg_match_table);

static int hi3798mv200_crg_probe(struct platform_device *pdev)
{
	struct hisi_crg_dev *crg;

	crg = devm_kmalloc(&pdev->dev, sizeof(*crg), GFP_KERNEL);
	if (!crg)
		return -ENOMEM;

	crg->funcs = of_device_get_match_data(&pdev->dev);
	if (!crg->funcs)
		return -ENOENT;

	crg->rstc = hisi_reset_init(pdev);
	if (!crg->rstc)
		return -ENOMEM;

	crg->clk_data = crg->funcs->register_clks(pdev);
	if (IS_ERR(crg->clk_data)) {
		hisi_reset_exit(crg->rstc);
		return PTR_ERR(crg->clk_data);
	}

	platform_set_drvdata(pdev, crg);
	return 0;
}

static void hi3798mv200_crg_remove(struct platform_device *pdev)
{
	struct hisi_crg_dev *crg = platform_get_drvdata(pdev);

	hisi_reset_exit(crg->rstc);
	crg->funcs->unregister_clks(pdev);
}

static struct platform_driver hi3798mv200_crg_driver = {
	.probe          = hi3798mv200_crg_probe,
	.remove		= hi3798mv200_crg_remove,
	.driver         = {
		.name   = "hi3798mv200-crg",
		.of_match_table = hi3798mv200_crg_match_table,
	},
};

static int __init hi3798mv200_crg_init(void)
{
	return platform_driver_register(&hi3798mv200_crg_driver);
}
core_initcall(hi3798mv200_crg_init);

static void __exit hi3798mv200_crg_exit(void)
{
	platform_driver_unregister(&hi3798mv200_crg_driver);
}
module_exit(hi3798mv200_crg_exit);

MODULE_LICENSE("GPL v2");
MODULE_DESCRIPTION("HiSilicon Hi3798MV200 CRG Driver");
