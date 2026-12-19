// SPDX-License-Identifier: GPL-2.0-only
/* Debian-only experiment: restore firmware's reserved G0 after safe blanking. */
#include <linux/init.h>
#include <linux/io.h>
#include <linux/kernel.h>
#include <linux/of.h>
#include <linux/of_reserved_mem.h>
#include <linux/string.h>

#define LOGO_START 0x3c000000U
#define LOGO_SIZE  0x04000000U
#define VDP_BASE   0xf8cc0000U
#define ENABLE    BIT(31)

static bool __init logo_buffer_reserved(u32 address, u32 bytes)
{
	return bytes && address >= LOGO_START && address < LOGO_START + LOGO_SIZE &&
		bytes <= LOGO_START + LOGO_SIZE - address;
}

static int __init histb_restore_boot_logo(void)
{
	struct device_node *chosen, *node;
	struct reserved_mem *reserved;
	const char *mode;
	void __iomem *vdp;
	u32 ctrl, work, stride, reso, bytes, address;
	unsigned int layer;
	bool enabled;

	if (!of_machine_is_compatible("hisilicon,hi3798mv200"))
		return 0;
	chosen = of_find_node_by_path("/chosen");
	enabled = chosen && !of_property_read_string(chosen,
		"hisilicon,boot-logo-handoff", &mode) && !strcmp(mode, "restore-v1");
	of_node_put(chosen);
	if (!enabled)
		return 0;
	node = of_find_node_by_path("/reserved-memory/boot-logo@3c000000");
	reserved = node ? of_reserved_mem_lookup(node) : NULL;
	enabled = reserved && reserved->base == LOGO_START && reserved->size == LOGO_SIZE &&
		of_device_is_available(node) && of_property_read_bool(node, "no-map") &&
		!of_property_read_bool(node, "reusable");
	of_node_put(node);
	if (!enabled) {
		pr_warn("histb-boot-logo: missing protected memory; keeping blank screen\n");
		return 0;
	}
	vdp = ioremap(VDP_BASE, 0x10000);
	if (!vdp)
		return 0;
	/* Do not restore an unknown video path or disturb another active G layer. */
	for (layer = 0; layer < 7; layer++)
		if ((readl(vdp + 0x800 + layer * 0x800) |
		     readl(vdp + 0xe80 + layer * 0x800)) & ENABLE)
			goto unsupported;
	for (layer = 1; layer < 6; layer++)
		if ((readl(vdp + 0x7000 + layer * 0x200) |
		     readl(vdp + 0x70e0 + layer * 0x200)) & ENABLE)
			goto unsupported;
	ctrl = readl(vdp + 0x7000);
	work = readl(vdp + 0x70e0);
	stride = (readl(vdp + 0x701c) & 0xffffU) * 16U;
	reso = readl(vdp + 0x7020);
	address = readl(vdp + 0x7010);
	pr_info("histb-boot-logo: G0 ctrl=%08x work=%08x addr=%08x stride=%u height=%u\n",
		ctrl, work, address, stride, ((reso >> 12) & 0xfffU) + 1U);
	pr_info("histb-boot-logo: bypass=%08x/%08x reso=%08x/%08x addr_work=%08x next=%08x/%08x\n",
		readl(vdp + 0x7028), readl(vdp + 0x70f0), reso, readl(vdp + 0x70ec),
		readl(vdp + 0x70e4), readl(vdp + 0x7018), readl(vdp + 0x70e8));
	/* Firmware has latched its disable before Linux. Only simple physical
	 * surfaces are supported; preserve every format/timing register as-is.
	 */
	/* read_mode=1 is VDP_RMODE_PROGRESSIVE (SDK vdp_ip_define.h). */
	if (ctrl != work || (ctrl & (BIT(24) | BIT(25))) || !(ctrl & BIT(26)) || !stride ||
	    !(readl(vdp + 0x7028) & 1U) || !(readl(vdp + 0x70f0) & 1U) ||
	    reso != readl(vdp + 0x70ec))
		goto unsupported;
	bytes = stride * (((reso >> 12) & 0xfffU) + 1U) + ((reso & 0xfffU) + 1U) * 4U;
	if (!logo_buffer_reserved(address, bytes) ||
	    !logo_buffer_reserved(readl(vdp + 0x70e4), bytes))
		goto unsupported;
	address = readl(vdp + 0x7018);
	if (address && !logo_buffer_reserved(address, bytes))
		goto unsupported;
	address = readl(vdp + 0x70e8);
	if (address && !logo_buffer_reserved(address, bytes))
		goto unsupported;
	if (!(ctrl & ENABLE)) {
		writel(ctrl | ENABLE, vdp + 0x7000);
		writel(readl(vdp + 0x7004) | 1U, vdp + 0x7004);
		readl(vdp + 0x7004);
	}
	pr_info("histb-boot-logo: restored reserved G0 until display driver takeover\n");
	iounmap(vdp);
	return 0;
unsupported:
	pr_warn("histb-boot-logo: unsupported firmware layout; keeping blank screen\n");
	iounmap(vdp);
	return 0;
}
early_initcall(histb_restore_boot_logo);
