// SPDX-License-Identifier: GPL-2.0+
/*
 * Hisilicon Fast Ethernet MDIO Bus Driver
 *
 * Copyright (c) 2016 HiSilicon Technologies Co., Ltd.
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/reset.h>
#include <linux/iopoll.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/of_address.h>
#include <linux/of_mdio.h>
#include <linux/platform_device.h>

#define MDIO_RWCTRL		0x00
#define MDIO_RO_DATA		0x04
#define MDIO_WRITE		BIT(13)
#define MDIO_RW_FINISH		BIT(15)
#define BIT_PHY_ADDR_OFFSET	8
#define BIT_WR_DATA_OFFSET	16

struct hisi_femac_mdio_data {
	struct clk *clk;
	void __iomem *membase;
	bool mv200;
};

static int hisi_femac_mdio_wait_ready(struct hisi_femac_mdio_data *data)
{
	u32 val;

	return readl_poll_timeout(data->membase + MDIO_RWCTRL,
				  val, val & MDIO_RW_FINISH, 20, 10000);
}

static int hisi_femac_mdio_read(struct mii_bus *bus, int mii_id, int regnum)
{
	struct hisi_femac_mdio_data *data = bus->priv;
	int ret;

	ret = hisi_femac_mdio_wait_ready(data);
	if (ret)
		return ret;

	writel((mii_id << BIT_PHY_ADDR_OFFSET) | regnum,
	       data->membase + MDIO_RWCTRL);

	if (data->mv200)
		usleep_range(500, 600);
	ret = hisi_femac_mdio_wait_ready(data);
	if (ret)
		return ret;

	return readl(data->membase + MDIO_RO_DATA) & 0xFFFF;
}

static int hisi_femac_mdio_write(struct mii_bus *bus, int mii_id, int regnum,
				 u16 value)
{
	struct hisi_femac_mdio_data *data = bus->priv;
	int ret;

	ret = hisi_femac_mdio_wait_ready(data);
	if (ret)
		return ret;

	writel(MDIO_WRITE | (value << BIT_WR_DATA_OFFSET) |
	       (mii_id << BIT_PHY_ADDR_OFFSET) | regnum,
	       data->membase + MDIO_RWCTRL);

	if (data->mv200)
		usleep_range(500, 600);
	return hisi_femac_mdio_wait_ready(data);
}

/* MV200 integrated PHY must be powered and reset before MDIO enumeration. */
static int hi3798mv200_fephy_init(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *child;
	struct reset_control *rst;
	struct clk *clk;
	void __iomem *ldo, *address;
	u32 phy_addr, val;
	int ret;

	ldo = devm_platform_ioremap_resource(pdev, 1);
	if (IS_ERR(ldo))
		return PTR_ERR(ldo);
	address = devm_platform_ioremap_resource(pdev, 2);
	if (IS_ERR(address))
		return PTR_ERR(address);
	child = of_get_next_available_child(dev->of_node, NULL);
	if (!child)
		return -EINVAL;
	ret = of_property_read_u32(child, "reg", &phy_addr);
	of_node_put(child);
	if (ret || phy_addr >= PHY_MAX_ADDR)
		return -EINVAL;
	rst = devm_reset_control_get_exclusive(dev, "phy");
	if (IS_ERR(rst))
		return dev_err_probe(dev, PTR_ERR(rst), "cannot get internal PHY reset\n");

	/* Vendor MV200: LDO enable/reset-release; leave voltage trim intact. */
	val = readl(ldo);
	val |= BIT(4) | BIT(6);
	val &= ~(BIT(5) | BIT(7));
	writel(val, ldo);
	clk = devm_clk_get_enabled(dev, "phy");
	if (IS_ERR(clk))
		return dev_err_probe(dev, PTR_ERR(clk), "cannot enable internal PHY clock\n");

	val = readl(address);
	writel((val & ~GENMASK(4, 0)) | phy_addr, address);
	ret = reset_control_assert(rst);
	if (ret)
		return ret;
	usleep_range(10, 1000);
	ret = reset_control_deassert(rst);
	if (ret)
		return ret;
	msleep(20);
	return 0;
}

static int hi3798mv200_expanded_read(struct mii_bus *bus, int addr, u16 reg)
{
	int ret = hisi_femac_mdio_write(bus, addr, 0x1e, reg);

	if (ret)
		return ret;
	return hisi_femac_mdio_read(bus, addr, 0x1d);
}

static int hi3798mv200_expanded_write(struct mii_bus *bus, int addr, u16 reg, u16 val)
{
	int ret = hisi_femac_mdio_write(bus, addr, 0x1e, reg);

	if (ret)
		return ret;
	return hisi_femac_mdio_write(bus, addr, 0x1d, val);
}

/* The vendor driver applies OTP trim before of_mdiobus_register()/ID reads. */
static int hi3798mv200_fephy_trim(struct mii_bus *bus, u32 addr, u32 trim)
{
	static const u16 regs[] = { 0x3050, 0x3051, 0x3052 };
	static const u16 masks[] = { 0x1f, 0x7, 0x3f };
	int i, val, ret;
	u16 expected;

	if (trim & ~(GENMASK(4, 0) | GENMASK(10, 8) | GENMASK(21, 16)))
		return -EINVAL;
	for (i = 0; i < ARRAY_SIZE(regs); i++) {
		val = hi3798mv200_expanded_read(bus, addr, regs[i]);
		if (val < 0)
			return val;
		expected = (trim >> (i * 8)) & masks[i];
		val = (val & ~masks[i]) | expected;
		ret = hi3798mv200_expanded_write(bus, addr, regs[i], val);
		if (ret)
			return ret;
		val = hi3798mv200_expanded_read(bus, addr, regs[i]);
		if (val < 0)
			return val;
		if ((val & masks[i]) != expected) {
			dev_err(bus->parent, "PHY trim %04x readback %04x, expected field %x\n",
				regs[i], val, expected);
			return -EIO;
		}
	}
	val = hi3798mv200_expanded_read(bus, addr, 0x3053);
	if (val < 0)
		return val;
	ret = hi3798mv200_expanded_write(bus, addr, 0x3053, val | BIT(0));
	if (ret)
		return ret;
	for (i = 0; i < 3000; i++) {
		usleep_range(100, 150);
		val = hi3798mv200_expanded_read(bus, addr, 0x3053);
		if (val < 0)
			return val;
		if (val & BIT(1))
			return 0;
	}
	return -ETIMEDOUT;
}

struct hi3798mv200_phy_id {
	int first;
	int second;
	int repeat_first;
	int repeat_second;
};

static int hi3798mv200_phy_id_ready(struct mii_bus *bus, u32 addr,
				    struct hi3798mv200_phy_id *id)
{
	id->first = hisi_femac_mdio_read(bus, addr, MII_PHYSID1);
	if (id->first < 0)
		return id->first;
	id->second = hisi_femac_mdio_read(bus, addr, MII_PHYSID2);
	if (id->second < 0)
		return id->second;
	id->repeat_first = hisi_femac_mdio_read(bus, addr, MII_PHYSID1);
	if (id->repeat_first < 0)
		return id->repeat_first;
	id->repeat_second = hisi_femac_mdio_read(bus, addr, MII_PHYSID2);
	if (id->repeat_second < 0)
		return id->repeat_second;
	if (id->first != id->repeat_first || id->second != id->repeat_second ||
	    !id->first || !id->second || id->first == 0xffff || id->second == 0xffff)
		return -EAGAIN;
	return 0;
}

static int hi3798mv200_mdio_init(struct platform_device *pdev, struct mii_bus *bus)
{
	struct hisi_femac_mdio_data *data = bus->priv;
	struct device_node *child;
	struct resource *res;
	void __iomem *port;
	u32 phy_addr, trim;
	int trim_ret;
	struct hi3798mv200_phy_id id = {};
	int i, ret, status;

	/* Vendor mdio_reg_reset(): stop both ports' autonomous MDIO access. */
	writel(0x8000, data->membase + MDIO_RWCTRL);
	for (i = 3; i <= 4; i++) {
		/* Shared with the MAC port resource; do not reserve it twice. */
		res = platform_get_resource(pdev, IORESOURCE_MEM, i);
		if (!res)
			return -EINVAL;
		port = devm_ioremap(&pdev->dev, res->start, resource_size(res));
		if (!port)
			return -ENOMEM;
		writel(1, port);
		writel(0x04631ea9, port + 8);
		writel(0, port + 12);
	}
	child = of_get_next_available_child(pdev->dev.of_node, NULL);
	if (!child)
		return -EINVAL;
	ret = of_property_read_u32(child, "reg", &phy_addr);
	trim_ret = of_property_read_u32(child, "hisilicon,phy-trim", &trim);
	of_node_put(child);
	if (ret)
		return ret;
	if (!trim_ret) {
		ret = hi3798mv200_fephy_trim(bus, phy_addr, trim);
		if (ret)
			return dev_err_probe(&pdev->dev, ret, "failed to apply PHY board trim\n");
	}

	/* Calibration completion does not guarantee that PHY ID is ready yet.
	 * Wait for stable IDs instead of relying on printk/full-scan delays.
	 */
	ret = read_poll_timeout(hi3798mv200_phy_id_ready, status,
				status != -EAGAIN, 10000, 500000, false,
				bus, phy_addr, &id);
	if (ret) {
		dev_err(&pdev->dev, "PHY %u ID not ready: %04x:%04x -> %04x:%04x\n",
			phy_addr, id.first, id.second, id.repeat_first, id.repeat_second);
		return ret;
	}
	return status;
}

static int hisi_femac_mdio_probe(struct platform_device *pdev)
{
	struct device_node *np = pdev->dev.of_node;
	struct mii_bus *bus;
	struct hisi_femac_mdio_data *data;
	int ret;

	bus = mdiobus_alloc_size(sizeof(*data));
	if (!bus)
		return -ENOMEM;

	bus->name = "hisi_femac_mii_bus";
	bus->read = &hisi_femac_mdio_read;
	bus->write = &hisi_femac_mdio_write;
	snprintf(bus->id, MII_BUS_ID_SIZE, "%s", pdev->name);
	bus->parent = &pdev->dev;

	data = bus->priv;
	data->mv200 = of_device_is_compatible(np, "hisilicon,hi3798mv200-femac-mdio");
	data->membase = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(data->membase)) {
		ret = PTR_ERR(data->membase);
		goto err_out_free_mdiobus;
	}

	data->clk = devm_clk_get(&pdev->dev, NULL);
	if (IS_ERR(data->clk)) {
		ret = PTR_ERR(data->clk);
		goto err_out_free_mdiobus;
	}

	if (data->mv200) {
		struct reset_control *rst;

		/* The MAC driver cannot release this while waiting for its PHY.
		 * Use a temporary exclusive handle, then allow the MAC driver to
		 * acquire the same line after MDIO enumeration.
		 */
		rst = reset_control_get_exclusive(&pdev->dev, "mac");
		if (IS_ERR(rst)) {
			ret = dev_err_probe(&pdev->dev, PTR_ERR(rst),
					    "cannot get FEMAC bus reset\n");
			goto err_out_free_mdiobus;
		}
		ret = reset_control_assert(rst);
		if (!ret) {
			usleep_range(200, 300);
			ret = reset_control_deassert(rst);
		}
		reset_control_put(rst);
		if (ret)
			goto err_out_free_mdiobus;
		usleep_range(100, 200);

		/* Force a real gate-off even if firmware left the MAC clock on. */
		ret = clk_prepare_enable(data->clk);
		if (ret)
			goto err_out_free_mdiobus;
		clk_disable_unprepare(data->clk);
		ret = hi3798mv200_fephy_init(pdev);
		if (ret)
			goto err_out_free_mdiobus;
	}

	ret = clk_prepare_enable(data->clk);
	if (ret)
		goto err_out_free_mdiobus;

	if (of_device_is_compatible(np, "hisilicon,hi3798mv200-femac-mdio")) {
		/* Vendor requires MDCK to be stable for 5ms before MDIO access. */
		usleep_range(5000, 6000);
		ret = hi3798mv200_mdio_init(pdev, bus);
		if (ret)
			goto err_out_disable_clk;
	}

	ret = of_mdiobus_register(bus, np);
	if (ret)
		goto err_out_disable_clk;

	platform_set_drvdata(pdev, bus);

	return 0;

err_out_disable_clk:
	clk_disable_unprepare(data->clk);
err_out_free_mdiobus:
	mdiobus_free(bus);
	return ret;
}

static void hisi_femac_mdio_remove(struct platform_device *pdev)
{
	struct mii_bus *bus = platform_get_drvdata(pdev);
	struct hisi_femac_mdio_data *data = bus->priv;

	mdiobus_unregister(bus);
	clk_disable_unprepare(data->clk);
	mdiobus_free(bus);
}

static const struct of_device_id hisi_femac_mdio_dt_ids[] = {
	{ .compatible = "hisilicon,hisi-femac-mdio" },
	{ .compatible = "hisilicon,hi3798mv200-femac-mdio" },
	{ }
};
MODULE_DEVICE_TABLE(of, hisi_femac_mdio_dt_ids);

static struct platform_driver hisi_femac_mdio_driver = {
	.probe = hisi_femac_mdio_probe,
	.remove_new = hisi_femac_mdio_remove,
	.driver = {
		.name = "hisi-femac-mdio",
		.of_match_table = hisi_femac_mdio_dt_ids,
	},
};

module_platform_driver(hisi_femac_mdio_driver);

MODULE_DESCRIPTION("Hisilicon Fast Ethernet MAC MDIO interface driver");
MODULE_AUTHOR("Dongpo Li <lidongpo@hisilicon.com>");
MODULE_LICENSE("GPL");
