// SPDX-License-Identifier: GPL-2.0-only
/*
 * HiSilicon Hi3798MV200 USB2 host PHY and controller bring-up.
 *
 * The MV200 USB2 block has no upstream driver of its own.  The vendor 4.4
 * kernel brings it up from its clock driver (clk-hiusb2.c): the PERI CRG
 * gates the controller bus/UTMI clocks (PERI_CRG46 @0xb8), resets the
 * controller and the INNO PHY (PERI_CRG47 @0xbc), and the INNO analog block
 * at 0xf9865000 needs board specific tuning for the MV200.
 *
 * The Debian port uses this block in host-only mode, so the OTG switch in
 * PERI_CTRL_USB3 (0x12c, bit 28) is kept cleared.  Bringing the PHY up once
 * at probe time is enough: the generic EHCI/OHCI platform drivers only need
 * their clocks gated and their resets released, which is done here.
 */

#include <linux/delay.h>
#include <linux/err.h>
#include <linux/io.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>

/* PERI CRG registers (offsets inside the crg syscon). */
#define USB2_CRG_CTRL			0x00b8	/* PERI_CRG46_USB2CTRL */
#define USB2_CRG_PHY			0x00bc	/* PERI_CRG47_USB2PHY */

/* PERI control register (offset inside the perictrl/sysctrl syscon). */
#define USB2_PERI_CTRL			0x012c	/* PERI_CTRL_USB3 */

/* USB2_CRG_CTRL */
#define USB2_BUS_CKEN			BIT(0)
#define USB2_OHCI48M_CKEN		BIT(1)
#define USB2_OHCI12M_CKEN		BIT(2)
#define USB2_OTG_UTMI_CKEN		BIT(3)
#define USB2_HST_PHY_CKEN		BIT(4)
#define USB2_UTMI0_CKEN			BIT(5)
#define USB2_UTMI1_CKEN			BIT(6)
#define USB2_BUS_SRST_REQ		BIT(12)
#define USB2_UTMI0_SRST_REQ		BIT(13)
#define USB2_UTMI1_SRST_REQ		BIT(14)
#define USB2_HST_PHY_SYST_REQ		BIT(16)
#define USB2_OTG_PHY_SYST_REQ		BIT(17)

#define USB2_CRG_CTRL_RESETS		(USB2_BUS_SRST_REQ | \
					 USB2_UTMI0_SRST_REQ | \
					 USB2_UTMI1_SRST_REQ | \
					 USB2_HST_PHY_SYST_REQ | \
					 USB2_OTG_PHY_SYST_REQ)

#define USB2_CRG_CTRL_CLOCKS		(USB2_BUS_CKEN | \
					 USB2_OHCI48M_CKEN | \
					 USB2_OHCI12M_CKEN | \
					 USB2_OTG_UTMI_CKEN | \
					 USB2_HST_PHY_CKEN | \
					 USB2_UTMI0_CKEN | \
					 USB2_UTMI1_CKEN)

/* USB2_CRG_PHY */
#define USB2_PHY01_REF_CKEN		BIT(0)
#define USB2_PHY01_SRST_REQ		BIT(4)
#define USB2_PHY0_SRST_TREQ		BIT(8)
#define USB2_PHY1_SRST_TREQ		BIT(9)
#define USB2_PHY01_TEST_SRST_REQ	BIT(15)

#define USB2_PHY_PORT_RESETS		(USB2_PHY0_SRST_TREQ | \
					 USB2_PHY1_SRST_TREQ)

/* USB2_PERI_CTRL */
#define USB2_2P_SS_WORD_IF_I		BIT(0)
#define USB2_2P_SS_ENA_INCR16_I		BIT(9)
#define USB2_OTG_SWITCH			BIT(28)

/* INNO USB2 PHY analog registers (second port is +0x400). */
#define INNO_PHY_CTRL00			0x00
#define INNO_PHY_CTRL14			0x14
#define INNO_PHY_CTRL18			0x18
#define INNO_PHY_CTRL28			0x28
#define INNO_PHY_CTRL78			0x78
#define INNO_PHY_PORT1_OFFSET		0x400

/*
 * MV200 tuning values, taken verbatim from the vendor 4.4 clock driver
 * (inno_phy_config_2p()): enable the 2-port super-speed interface, set the
 * disconnect threshold and pre-emphasis for both ports.
 */
static void hi3798mv200_inno_phy_config(void __iomem *base)
{
	mdelay(2);
	writel(0x4, base + INNO_PHY_CTRL18);
	mdelay(2);

	writel(0x1c, base + INNO_PHY_CTRL00);
	udelay(20);
	writel(0x14, base + INNO_PHY_CTRL78);
	udelay(20);
	writel(0x1b, base + INNO_PHY_CTRL28);
	udelay(20);
	writel(0x7, base + INNO_PHY_CTRL18);
	udelay(20);
	writel(0x92, base + INNO_PHY_CTRL14);
	udelay(20);

	writel(0x1c, base + INNO_PHY_PORT1_OFFSET + INNO_PHY_CTRL00);
	udelay(20);
	writel(0x1b, base + INNO_PHY_PORT1_OFFSET + INNO_PHY_CTRL28);
	udelay(20);
}

static int hi3798mv200_usb2_phy_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct regmap *crg, *peri;
	void __iomem *base;
	u32 val;

	base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(base))
		return PTR_ERR(base);

	crg = syscon_regmap_lookup_by_phandle(dev->of_node, "hisilicon,crg");
	if (IS_ERR(crg))
		return dev_err_probe(dev, PTR_ERR(crg),
				     "missing hisilicon,crg phandle\n");

	peri = syscon_regmap_lookup_by_phandle(dev->of_node,
					       "hisilicon,perictrl");
	if (IS_ERR(peri))
		return dev_err_probe(dev, PTR_ERR(peri),
				     "missing hisilicon,perictrl phandle\n");

	/* Hold the controller and both PHY ports in reset first. */
	regmap_update_bits(crg, USB2_CRG_CTRL, USB2_CRG_CTRL_RESETS,
			   USB2_CRG_CTRL_RESETS);
	udelay(200);
	regmap_update_bits(crg, USB2_CRG_PHY, USB2_PHY_PORT_RESETS,
			   USB2_PHY_PORT_RESETS);
	udelay(200);

	/*
	 * Host mode.  Bit 28 selects device mode when set; the vendor OTG
	 * driver leaves it clear for host boot.  The two 2-port super-speed
	 * bits are only valid on FPGA builds, so clear them.
	 */
	regmap_read(peri, USB2_PERI_CTRL, &val);
	val &= ~(USB2_2P_SS_WORD_IF_I | USB2_2P_SS_ENA_INCR16_I |
		 USB2_OTG_SWITCH);
	regmap_write(peri, USB2_PERI_CTRL, val);
	udelay(100);

	/* PHY reference clock on, then release the PHY power-on reset. */
	regmap_update_bits(crg, USB2_CRG_PHY, USB2_PHY01_REF_CKEN,
			   USB2_PHY01_REF_CKEN);
	udelay(300);
	regmap_update_bits(crg, USB2_CRG_PHY, USB2_PHY01_TEST_SRST_REQ, 0);
	udelay(200);
	regmap_update_bits(crg, USB2_CRG_PHY, USB2_PHY01_SRST_REQ, 0);
	udelay(500);

	hi3798mv200_inno_phy_config(base);

	/* Release the per-port resets; give the comparators time to settle. */
	regmap_update_bits(crg, USB2_CRG_PHY, USB2_PHY_PORT_RESETS, 0);
	mdelay(2);

	/* Controller clocks on, then release the controller resets. */
	regmap_update_bits(crg, USB2_CRG_CTRL, USB2_CRG_CTRL_CLOCKS,
			   USB2_CRG_CTRL_CLOCKS);
	udelay(200);
	regmap_update_bits(crg, USB2_CRG_CTRL, USB2_CRG_CTRL_RESETS, 0);
	udelay(200);

	dev_info(dev, "USB2 host PHY and controller clocks enabled\n");
	return 0;
}

static const struct of_device_id hi3798mv200_usb2_phy_of_match[] = {
	{ .compatible = "hisilicon,hi3798mv200-usb2-phy" },
	{ }
};
MODULE_DEVICE_TABLE(of, hi3798mv200_usb2_phy_of_match);

static struct platform_driver hi3798mv200_usb2_phy_driver = {
	.probe = hi3798mv200_usb2_phy_probe,
	.driver = {
		.name = "hi3798mv200-usb2-phy",
		.of_match_table = hi3798mv200_usb2_phy_of_match,
	},
};
module_platform_driver(hi3798mv200_usb2_phy_driver);

MODULE_DESCRIPTION("HiSilicon Hi3798MV200 USB2 host PHY bring-up");
MODULE_LICENSE("GPL");
