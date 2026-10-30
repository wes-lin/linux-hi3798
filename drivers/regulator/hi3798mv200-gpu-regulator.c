// SPDX-License-Identifier: GPL-2.0-only
/* Voltage encoding from vendor hi3798mv200-regulator.c (5 mV steps). */
#include <linux/delay.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/regulator/driver.h>
#include <linux/regulator/of_regulator.h>

#define GPU_VOLTAGE_REG 0x20
#define GPU_VOLTAGE_BASE 0x100dd
#define GPU_VOLTAGE_STEP_CODE BIT(17)
#define GPU_MIN_UV 700000
#define GPU_MAX_UV 1250000
#define GPU_STEP_UV 5000

struct mv200_gpu_regulator {
	struct regmap *pmc;
};

static int mv200_gpu_get_voltage(struct regulator_dev *rdev)
{
	struct mv200_gpu_regulator *gpu = rdev_get_drvdata(rdev);
	u32 value, code;
	int ret = regmap_read(gpu->pmc, GPU_VOLTAGE_REG, &value);

	if (ret)
		return ret;
	if (value < GPU_VOLTAGE_BASE)
		return -EINVAL;
	value -= GPU_VOLTAGE_BASE;
	if (value % GPU_VOLTAGE_STEP_CODE)
		return -EINVAL;
	code = value / GPU_VOLTAGE_STEP_CODE;
	if (code > (GPU_MAX_UV - GPU_MIN_UV) / GPU_STEP_UV)
		return -EINVAL;
	return GPU_MAX_UV - code * GPU_STEP_UV;
}

static int mv200_gpu_set_voltage(struct regulator_dev *rdev, int min_uv,
				 int max_uv, unsigned int *selector)
{
	struct mv200_gpu_regulator *gpu = rdev_get_drvdata(rdev);
	unsigned int code;
	int actual, ret;

	min_uv = max(min_uv, GPU_MIN_UV);
	max_uv = min(max_uv, GPU_MAX_UV);
	if (min_uv > max_uv)
		return -EINVAL;
	code = (GPU_MAX_UV - min_uv) / GPU_STEP_UV;
	actual = GPU_MAX_UV - code * GPU_STEP_UV;
	if (actual > max_uv)
		return -EINVAL;
	ret = regmap_write(gpu->pmc, GPU_VOLTAGE_REG,
		GPU_VOLTAGE_BASE + code * GPU_VOLTAGE_STEP_CODE);
	if (ret)
		return ret;
	*selector = code;
	usleep_range(1000, 1100);
	return 0;
}

static const struct regulator_ops mv200_gpu_regulator_ops = {
	.get_voltage = mv200_gpu_get_voltage,
	.set_voltage = mv200_gpu_set_voltage,
};

static const struct regulator_desc mv200_gpu_desc = {
	.name = "mv200-gpu-voltage",
	.type = REGULATOR_VOLTAGE,
	.owner = THIS_MODULE,
	.ops = &mv200_gpu_regulator_ops,
	.continuous_voltage_range = true,
};

static int mv200_gpu_regulator_probe(struct platform_device *pdev)
{
	struct mv200_gpu_regulator *gpu;
	struct regulator_config config = { .dev = &pdev->dev,
		.of_node = pdev->dev.of_node };
	struct regulator_dev *rdev;

	gpu = devm_kzalloc(&pdev->dev, sizeof(*gpu), GFP_KERNEL);
	if (!gpu)
		return -ENOMEM;
	gpu->pmc = syscon_regmap_lookup_by_phandle(pdev->dev.of_node, "hisilicon,pmc");
	if (IS_ERR(gpu->pmc))
		return PTR_ERR(gpu->pmc);
	config.driver_data = gpu;
	config.init_data = of_get_regulator_init_data(&pdev->dev,
		pdev->dev.of_node, &mv200_gpu_desc);
	if (!config.init_data)
		return -EINVAL;
	rdev = devm_regulator_register(&pdev->dev, &mv200_gpu_desc, &config);
	return PTR_ERR_OR_ZERO(rdev);
}

static const struct of_device_id mv200_gpu_regulator_match[] = {
	{ .compatible = "hisilicon,hi3798mv200-volt" }, { }
};
MODULE_DEVICE_TABLE(of, mv200_gpu_regulator_match);
static struct platform_driver mv200_gpu_regulator_driver = {
	.probe = mv200_gpu_regulator_probe,
	.driver = { .name = "hi3798mv200-gpu-regulator",
		.of_match_table = mv200_gpu_regulator_match },
};
module_platform_driver(mv200_gpu_regulator_driver);
MODULE_LICENSE("GPL");
