// SPDX-License-Identifier: GPL-2.0-only
/* Hi3798MV200 GPU clock sequence from the vendor clk-higpu.c.
 * Experimental bring-up: permit only the common 400 MHz operating point.
 */
#include <linux/clk-provider.h>
#include <linux/delay.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>

#define GPU_GATE 0xd4
#define GPU_LP 0x124
#define GPU_GATE_MASK (BIT(0) | BIT(8) | BIT(9))
#define GPU_RESET BIT(4)
/* PMC offsets include the vendor's regulator-node base offset of 0x20. */
#define GPU_FREQ 0x54
#define GPU_COUNTER_BYPASS 0xb0

struct mv200_gpu_clock {
	struct clk_hw hw;
	struct regmap *crg, *pmc;
};

static struct mv200_gpu_clock *to_gpu(struct clk_hw *hw)
{
	return container_of(hw, struct mv200_gpu_clock, hw);
}

static int mv200_gpu_prepare(struct clk_hw *hw)
{
	struct mv200_gpu_clock *gpu = to_gpu(hw);
	int ret;

	ret = regmap_update_bits(gpu->pmc, GPU_COUNTER_BYPASS, BIT(0), 0);
	if (ret)
		return ret;
	ret = regmap_update_bits(gpu->pmc, GPU_FREQ,
		BIT(20) | BIT(16) | GENMASK(15, 0), BIT(20) | 0x2fff);
	if (ret)
		return ret;
	return regmap_update_bits(gpu->crg, GPU_LP, BIT(9), 0);
}

static int mv200_gpu_enable(struct clk_hw *hw)
{
	struct mv200_gpu_clock *gpu = to_gpu(hw);
	int ret;

	ret = regmap_update_bits(gpu->crg, GPU_GATE, GPU_GATE_MASK, GPU_GATE_MASK);
	if (ret)
		return ret;
	ret = regmap_update_bits(gpu->crg, GPU_GATE, GPU_RESET, GPU_RESET);
	if (!ret) {
		udelay(1);
		ret = regmap_update_bits(gpu->crg, GPU_GATE, GPU_RESET, 0);
	}
	if (ret)
		regmap_update_bits(gpu->crg, GPU_GATE, GPU_GATE_MASK, 0);
	return ret;
}

static void mv200_gpu_disable(struct clk_hw *hw)
{
	regmap_update_bits(to_gpu(hw)->crg, GPU_GATE, GPU_GATE_MASK, 0);
}

static unsigned long mv200_gpu_rate(struct clk_hw *hw, unsigned long parent)
{
	static const unsigned long rates[] = {
		800000000, 400000000, 750000000, 600000000,
		300000000, 675000000, 500000000, 200000000,
	};
	u32 value;

	if (regmap_read(to_gpu(hw)->crg, GPU_LP, &value))
		return 0;
	return rates[value & 7];
}

static long mv200_gpu_round(struct clk_hw *hw, unsigned long rate,
			   unsigned long *parent)
{
	return 400000000;
}

static int mv200_gpu_set_rate(struct clk_hw *hw, unsigned long rate,
			     unsigned long parent)
{
	struct mv200_gpu_clock *gpu = to_gpu(hw);
	u32 trend = rate > mv200_gpu_rate(hw, parent) ? BIT(18) : 0;
	int ret;

	if (rate != 400000000)
		return -EINVAL;
	ret = regmap_update_bits(gpu->pmc, GPU_FREQ, BIT(18), trend);
	if (ret)
		return ret;
	ret = regmap_update_bits(gpu->crg, GPU_LP, 7, 1);
	if (ret)
		return ret;
	ret = regmap_update_bits(gpu->pmc, GPU_FREQ, BIT(21), BIT(21));
	if (ret)
		return ret;
	return regmap_update_bits(gpu->pmc, GPU_FREQ, BIT(21), 0);
}

static const struct clk_ops mv200_gpu_ops = {
	.prepare = mv200_gpu_prepare,
	.enable = mv200_gpu_enable,
	.disable = mv200_gpu_disable,
	.recalc_rate = mv200_gpu_rate,
	.round_rate = mv200_gpu_round,
	.set_rate = mv200_gpu_set_rate,
};

static int mv200_gpu_clock_probe(struct platform_device *pdev)
{
	struct mv200_gpu_clock *gpu;
	struct clk_init_data init = { .name = "mv200_gpu", .ops = &mv200_gpu_ops,
		.flags = CLK_GET_RATE_NOCACHE };
	int ret;

	gpu = devm_kzalloc(&pdev->dev, sizeof(*gpu), GFP_KERNEL);
	if (!gpu)
		return -ENOMEM;
	gpu->crg = syscon_regmap_lookup_by_phandle(pdev->dev.of_node, "hisilicon,crg");
	if (IS_ERR(gpu->crg))
		return PTR_ERR(gpu->crg);
	gpu->pmc = syscon_regmap_lookup_by_phandle(pdev->dev.of_node, "hisilicon,pmc");
	if (IS_ERR(gpu->pmc))
		return PTR_ERR(gpu->pmc);
	gpu->hw.init = &init;
	ret = devm_clk_hw_register(&pdev->dev, &gpu->hw);
	if (ret)
		return ret;
	return devm_of_clk_add_hw_provider(&pdev->dev, of_clk_hw_simple_get, &gpu->hw);
}

static const struct of_device_id mv200_gpu_clock_match[] = {
	{ .compatible = "hisilicon,hi3798mv200-gpu-clock" }, { }
};
MODULE_DEVICE_TABLE(of, mv200_gpu_clock_match);
static struct platform_driver mv200_gpu_clock_driver = {
	.probe = mv200_gpu_clock_probe,
	.driver = { .name = "hi3798mv200-gpu-clock", .of_match_table = mv200_gpu_clock_match },
};
module_platform_driver(mv200_gpu_clock_driver);
MODULE_LICENSE("GPL");
