// SPDX-License-Identifier: GPL-2.0-or-later
/* Hi3798MV200 internal FEPHY v330 initialization from the vendor SDK. */
#include <linux/delay.h>
#include <linux/module.h>
#include <linux/phy.h>
#include <linux/property.h>

#define FEPHY_V330_ID 0x20669853
#define FEPHY_EXP_DATA 0x1d
#define FEPHY_EXP_ADDR 0x1e

static const u32 fephy_v330_patch[] = {
	0x33f9, 0xbd,
	0x33fa, 0x34,
	0x33fb, 0x00,
	0x33fc, 0x39,
	0x3400, 0x39,
	0x3401, 0xcc,
	0x3402, 0x2a,
	0x3403, 0x01,
	0x3404, 0xfd,
	0x3405, 0xff,
	0x3406, 0xf0,
	0x3407, 0xf6,
	0x3408, 0x34,
	0x3409, 0x24,
	0x340a, 0x26,
	0x340b, 0x05,
	0x340c, 0xc6,
	0x340d, 0x01,
	0x340e, 0xf7,
	0x340f, 0x34,
	0x3410, 0x24,
	0x3411, 0xc6,
	0x3412, 0xfc,
	0x3413, 0xf7,
	0x3414, 0x01,
	0x3415, 0x59,
	0x3416, 0x5c,
	0x3417, 0xf7,
	0x3418, 0x01,
	0x3419, 0x5b,
	0x341a, 0xc6,
	0x341b, 0x01,
	0x341c, 0xf7,
	0x341d, 0x01,
	0x341e, 0x5a,
	0x341f, 0x5c,
	0x3420, 0xf7,
	0x3421, 0x01,
	0x3422, 0x5c,
	0x3423, 0x39,
	0x3424, 0x00,
	0x3400, 0x01,
	0x33f8, 0x01,
};

static int fephy_v330_config_init(struct phy_device *phydev)
{
	int ret, restore, val, i;

	ret = phy_set_bits(phydev, MII_BMCR, BMCR_PDOWN);
	if (ret)
		return ret;
	for (i = 0; i < ARRAY_SIZE(fephy_v330_patch); i += 2) {
		ret = phy_write(phydev, FEPHY_EXP_ADDR, fephy_v330_patch[i]);
		if (ret)
			break;
		ret = phy_write(phydev, FEPHY_EXP_DATA, fephy_v330_patch[i + 1]);
		if (ret)
			break;
	}
	restore = phy_clear_bits(phydev, MII_BMCR, BMCR_PDOWN);
	if (ret)
		return ret;
	if (restore)
		return restore;

	if (device_property_present(&phydev->mdio.dev, "hisilicon,phy-trim"))
		return 0;

	/* Vendor fallback with no board OTP trim data: wait for auto-trim. */
	for (i = 0; i < 3; i++) {
		msleep(250);
		ret = phy_write(phydev, FEPHY_EXP_ADDR, 0x3057);
		if (ret)
			return ret;
		val = phy_read(phydev, FEPHY_EXP_DATA);
		if (val < 0)
			return val;
		if (val & BIT(0))
			return 0;
	}
	phydev_warn(phydev, "internal PHY auto-trim not ready\n");
	return 0;
}

static struct phy_driver fephy_driver[] = {
	{
		.phy_id = FEPHY_V330_ID,
		.phy_id_mask = 0xfffffff0,
		.name = "HiSilicon FEPHY v330",
		.flags = PHY_IS_INTERNAL,
		.soft_reset = genphy_soft_reset,
		.config_init = fephy_v330_config_init,
		.config_aneg = genphy_config_aneg,
		.read_status = genphy_read_status,
		.suspend = genphy_suspend,
		.resume = genphy_resume,
	},
};
module_phy_driver(fephy_driver);

static const struct mdio_device_id fephy_id[] = {
	{ FEPHY_V330_ID, 0xfffffff0 },
	{ }
};
MODULE_DEVICE_TABLE(mdio, fephy_id);
MODULE_DESCRIPTION("HiSilicon integrated Fast Ethernet PHY v330");
MODULE_LICENSE("GPL");
