// SPDX-License-Identifier: GPL-2.0-only
/* Hi3798MV200 Tsensor, following the SDK PM temperature/OTP read path. */
#include <linux/delay.h>
#include <linux/hwmon.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>

#define SENSOR_CONTROL 0x00
#define SENSOR_DATA 0x08
#define OTP_STATUS 0x0c
#define OTP_DATA 0x10
#define OTP_READ_ADDRESS 0x18
#define OTP_TEMPERATURE_TRIM 0x258

struct hi3798mv200_temp {
	void __iomem *sensor;
	int offset;
};

/* Never access OTP programming data/address/start registers. */
static int hi3798mv200_temperature_offset(void __iomem *otp, int *offset)
{
	u32 val, trim;
	int ret;

	ret = readl_poll_timeout(otp + OTP_STATUS, val, val & BIT(0), 10, 10000);
	if (ret)
		return ret;
	writel((readl(otp) & ~3U) | 2U, otp);
	writel(2, otp + 4); /* Read enable, write selection/enable cleared. */
	writel(OTP_TEMPERATURE_TRIM, otp + OTP_READ_ADDRESS);
	usleep_range(10, 20);
	ret = readl_poll_timeout(otp + OTP_STATUS, val, val & BIT(0), 10, 10000);
	if (ret)
		return ret;
	trim = readl(otp + OTP_DATA);
	if (trim == U32_MAX)
		return -EIO;
	*offset = (trim >> 18) & 0xf;
	if (trim & BIT(22))
		*offset = -*offset;
	return 0;
}

static int hi3798mv200_temp_read(struct device *dev, enum hwmon_sensor_types type,
			       u32 attr, int channel, long *value)
{
	struct hi3798mv200_temp *data = dev_get_drvdata(dev);
	u32 sample, sum = 0;
	int i, average;

	if (type != hwmon_temp || attr != hwmon_temp_input)
		return -EOPNOTSUPP;
	for (i = 0; i < 4; i++) {
		sample = readl(data->sensor + SENSOR_DATA + 4 * i);
		sum += sample & 0x3ff;
		sum += (sample >> 16) & 0x3ff;
	}
	if (!sum || sum == 8 * 0x3ff)
		return -EAGAIN;
	average = sum / 8;
	/* MV200 formula; MV300 and CV200 use different coefficients. */
	*value = ((average - 138) * 165000L) / 793 - 40000 + data->offset * 1000;
	return 0;
}

static umode_t hi3798mv200_temp_visible(const void *data, enum hwmon_sensor_types type,
				      u32 attr, int channel)
{
	return type == hwmon_temp && attr == hwmon_temp_input ? 0444 : 0;
}

static const struct hwmon_ops hi3798mv200_temp_ops = {
	.is_visible = hi3798mv200_temp_visible,
	.read = hi3798mv200_temp_read,
};

static const struct hwmon_channel_info * const hi3798mv200_temp_info[] = {
	HWMON_CHANNEL_INFO(temp, HWMON_T_INPUT),
	NULL,
};

static const struct hwmon_chip_info hi3798mv200_temp_chip = {
	.ops = &hi3798mv200_temp_ops,
	.info = hi3798mv200_temp_info,
};

static int hi3798mv200_temp_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct hi3798mv200_temp *data;
	struct device *hwmon;
	void __iomem *otp;
	int ret;

	data = devm_kzalloc(dev, sizeof(*data), GFP_KERNEL);
	if (!data)
		return -ENOMEM;
	data->sensor = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(data->sensor))
		return PTR_ERR(data->sensor);
	otp = devm_platform_ioremap_resource(pdev, 1);
	if (IS_ERR(otp))
		return PTR_ERR(otp);
	ret = hi3798mv200_temperature_offset(otp, &data->offset);
	if (ret)
		return dev_err_probe(dev, ret, "cannot read Tsensor OTP calibration\n");
	writel(0x72, data->sensor + SENSOR_CONTROL);
	msleep(20);
	hwmon = devm_hwmon_device_register_with_info(dev, "hi3798mv200", data,
						    &hi3798mv200_temp_chip, NULL);
	return PTR_ERR_OR_ZERO(hwmon);
}

static const struct of_device_id hi3798mv200_temp_match[] = {
	{ .compatible = "hisilicon,hi3798mv200-tsensor" },
	{ }
};
MODULE_DEVICE_TABLE(of, hi3798mv200_temp_match);

static struct platform_driver hi3798mv200_temp_driver = {
	.probe = hi3798mv200_temp_probe,
	.driver = {
		.name = "hi3798mv200-tsensor",
		.of_match_table = hi3798mv200_temp_match,
	},
};
module_platform_driver(hi3798mv200_temp_driver);
MODULE_DESCRIPTION("Hi3798MV200 SoC temperature monitor");
MODULE_LICENSE("GPL");
