// SPDX-License-Identifier: GPL-2.0-only
/* MV200's third USB2 port belongs to xHCI, independently of EHCI/OHCI.
 * Register sequence follows the vendor hi3798mv2x clk-hiusb3.c.
 * Only the INNO high-speed path is enabled; leave COMBPHY/SATA untouched.
 */
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/usb.h>
#include <linux/usb/hcd.h>
#include "xhci-plat.h"

#define CRG_USB3 0xb0
#define CRG_PHY 0xbc
#define PHY_MASK (BIT(2) | BIT(6) | BIT(10) | BIT(16))
#define HOST_MASK (GENMASK(6, 0) | BIT(12))
#define PERI_USB5 0x134

struct mv200_usb {
	struct regmap *crg, *peri;
	u32 host_saved, phy_saved, port_saved;
};

static void mv200_usb_restore(void *data)
{
	struct mv200_usb *usb = data;

	/* Masked writes preserve the running EHCI/OHCI PHY0/PHY1 state. */
	regmap_update_bits(usb->crg, CRG_USB3, HOST_MASK, usb->host_saved);
	regmap_update_bits(usb->crg, CRG_PHY, PHY_MASK, usb->phy_saved);
	regmap_update_bits(usb->peri, PERI_USB5, BIT(5), usb->port_saved);
}

static int mv200_usb_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct mv200_usb *usb;
	void __iomem *phy, *host;
	struct resource *res;
	u32 value;
	int ret;

	usb = devm_kzalloc(dev, sizeof(*usb), GFP_KERNEL);
	if (!usb)
		return -ENOMEM;
	usb->crg = syscon_regmap_lookup_by_phandle(dev->of_node, "hisilicon,crg");
	if (IS_ERR(usb->crg))
		return dev_err_probe(dev, PTR_ERR(usb->crg), "missing CRG\n");
	usb->peri = syscon_regmap_lookup_by_phandle(dev->of_node, "hisilicon,perictrl");
	if (IS_ERR(usb->peri))
		return dev_err_probe(dev, PTR_ERR(usb->peri), "missing PERI\n");
	res = platform_get_resource(pdev, IORESOURCE_MEM, 1);
	phy = devm_ioremap_resource(dev, res);
	if (IS_ERR(phy))
		return PTR_ERR(phy);
	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!res)
		return -EINVAL;
	/* Temporary, unclaimed mapping: xhci_plat_probe owns this resource. */
	host = ioremap(res->start, resource_size(res));
	if (!host)
		return -ENOMEM;
	ret = regmap_read(usb->crg, CRG_USB3, &usb->host_saved);
	if (!ret)
		ret = regmap_read(usb->crg, CRG_PHY, &usb->phy_saved);
	if (!ret)
		ret = regmap_read(usb->peri, PERI_USB5, &usb->port_saved);
	if (ret) {
		iounmap(host);
		return ret;
	}
	ret = devm_add_action_or_reset(dev, mv200_usb_restore, usb);
	if (ret) {
		iounmap(host);
		return ret;
	}
	/* Disable the SuperSpeed lane rather than changing the shared mux. */
	regmap_update_bits(usb->peri, PERI_USB5, BIT(5), BIT(5));
	regmap_update_bits(usb->crg, CRG_PHY, BIT(2), BIT(2));
	udelay(300);
	regmap_update_bits(usb->crg, CRG_PHY, BIT(16), 0);
	udelay(200);
	regmap_update_bits(usb->crg, CRG_PHY, BIT(6), 0);
	udelay(200);
	mdelay(2);
	writel(0x4, phy + 0x18);
	mdelay(2);
	writel(0x1c, phy);
	udelay(20);
	writel(0xc1, phy + 0x44);
	udelay(20);
	writel(0x5b, phy + 0x28);
	udelay(20);
	writel(0x7, phy + 0x18);
	udelay(20);
	writel(0x92, phy + 0x14);
	udelay(20);
	regmap_update_bits(usb->crg, CRG_PHY, BIT(10), 0);
	mdelay(2);
	regmap_update_bits(usb->crg, CRG_USB3, BIT(0) | BIT(5) | BIT(6),
			   BIT(0) | BIT(5) | BIT(6));
	udelay(100);
	regmap_update_bits(usb->crg, CRG_USB3, BIT(12), 0);
	udelay(200);
	value = readl(host + 0xc200);
	value &= ~(BIT(3) | BIT(4) | BIT(30));
	writel(value, host + 0xc200);
	value = readl(host + 0xc110);
	value = (value & ~GENMASK(13, 12)) | BIT(12);
	writel(value, host + 0xc110);
	regmap_update_bits(usb->crg, CRG_USB3, GENMASK(4, 1), GENMASK(4, 1));
	mdelay(1);
	writel(0x23100000, host + 0xc108);
	writel(0x23180000, host + 0xc10c);
	udelay(200);
	iounmap(host);
	ret = xhci_plat_probe(pdev, NULL, NULL);
	if (!ret)
		dev_info(dev, "MV200 third USB2 port enabled; SuperSpeed disabled\n");
	return ret;
}

static const struct of_device_id mv200_usb_match[] = {
	{ .compatible = "hisilicon,hi3798mv200-xhci" },
	{ }
};
MODULE_DEVICE_TABLE(of, mv200_usb_match);

static struct platform_driver mv200_usb_driver = {
	.probe = mv200_usb_probe,
	.remove_new = xhci_plat_remove,
	.shutdown = usb_hcd_platform_shutdown,
	.driver = {
		.name = "hi3798mv200-xhci",
		.of_match_table = mv200_usb_match,
	},
};
module_platform_driver(mv200_usb_driver);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Hi3798MV200 xHCI INNO USB2 host initialization");
