// SPDX-License-Identifier: GPL-2.0-only
/* HiSTB fastboot passes its legacy parameter list in x3 alongside the FDT. */
#include <linux/etherdevice.h>
#include <linux/export.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/of.h>
#include <linux/of_fdt.h>
#include <linux/slab.h>
#include <linux/sizes.h>
#include <linux/unaligned.h>

#include <asm/hisi-bootparams.h>
#include <asm/setup.h>

#define HISI_TAG_ADDR		0x100
#define HISI_TAG_LIMIT		SZ_64K
#define HISI_ATAG_CORE		0x54410001
#define HISI_ATAG_MAC		0x726d6d73
#define HISI_ATAG_CMDLINE	0x54410009
#define HISI_ATAG_PARAM		0x70000001
#define HISI_PARAM_VERSION	0x00100000
#define HISI_PARAM_ITEM_SIZE	12

static u8 boot_mac[ETH_ALEN] __initdata;
static bool boot_mac_valid __initdata;

/* Offsets and lengths below follow fastboot arch/arm/lib/tags.c. */
static int __init hisi_param_mac(const u8 *data, size_t len, u8 *mac)
{
	u32 count, size, table;
	size_t offset, length;
	char text[18];
	unsigned int i;

	if (len < 12 || get_unaligned_le32(data) != HISI_PARAM_VERSION)
		return -EINVAL;
	count = get_unaligned_le32(data + 4);
	size = get_unaligned_le32(data + 8);
	if (size > len - 12 || count > size / HISI_PARAM_ITEM_SIZE)
		return -EINVAL;
	table = count * HISI_PARAM_ITEM_SIZE;
	for (i = 0; i < count; i++) {
		const u8 *item = data + 12 + i * HISI_PARAM_ITEM_SIZE;

		offset = get_unaligned_le16(item + 8);
		length = get_unaligned_le16(item + 10);
		if (offset > size - table || length > size - table - offset)
			return -EINVAL;
		if (memcmp(item, "ethaddr", 8))
			continue;
		if (length != 17 && length != 18)
			return -EINVAL;
		if (length == 18 && data[12 + table + offset + 17])
			return -EINVAL;
		memcpy(text, data + 12 + table + offset, 17);
		text[17] = '\0';
		if (!mac_pton(text, mac) || !is_valid_ether_addr(mac))
			return -EINVAL;
		return 0;
	}
	return -ENOENT;
}

static int __init hisi_tags_mac(const u8 *data, size_t len, u8 *mac)
{
	u8 candidate[ETH_ALEN], param_mac[ETH_ALEN];
	bool found = false, param_found = false;
	size_t pos = 0, bytes;
	u32 words, tag;
	int ret;

	if (len < 8 || get_unaligned_le32(data + 4) != HISI_ATAG_CORE)
		return -EINVAL;
	while (len - pos >= 8) {
		words = get_unaligned_le32(data + pos);
		tag = get_unaligned_le32(data + pos + 4);
		if (!words) {
			if (tag)
				return -EINVAL;
			if (!found && !param_found)
				return -ENOENT;
			ether_addr_copy(mac, found ? candidate : param_mac);
			return 0;
		}
		if (words < 2 || words > (len - pos) / 4)
			return -EINVAL;
		bytes = (size_t)words * 4;
		if (tag == HISI_ATAG_MAC && bytes >= 8 + ETH_ALEN &&
		    is_valid_ether_addr(data + pos + 8)) {
			ether_addr_copy(candidate, data + pos + 8);
			found = true;
		} else if (tag == HISI_ATAG_PARAM) {
			ret = hisi_param_mac(data + pos + 8, bytes - 8, param_mac);
			if (!ret)
				param_found = true;
			else if (ret != -ENOENT)
				return ret;
		}
		pos += bytes;
	}
	return -EINVAL;
}

/* fastboot passes its environment bootargs in an ARM ATAG at x3. */
static int __init hisi_tags_cmdline(const u8 *data, size_t len,
                                    const char **line, size_t *length)
{
    size_t pos = 0, bytes;
    const char *candidate = NULL;
    size_t candidate_len = 0;
    u32 words, tag;

    if (len < 8 || get_unaligned_le32(data + 4) != HISI_ATAG_CORE)
        return -EINVAL;
    while (len - pos >= 8) {
        words = get_unaligned_le32(data + pos);
        tag = get_unaligned_le32(data + pos + 4);
        if (!words) {
            if (tag)
                return -EINVAL;
            if (!candidate)
                return -ENOENT;
            *line = candidate;
            *length = candidate_len;
            return 0;
        }
        if (words < 2 || words > (len - pos) / 4)
            return -EINVAL;
        bytes = (size_t)words * 4;
        if (tag == HISI_ATAG_CMDLINE) {
            const char *value = (const char *)data + pos + 8;
            const char *end = memchr(value, 0, bytes - 8);

            if (!end || end == value || end - value >= COMMAND_LINE_SIZE)
                return -EINVAL;
            candidate = value;
            candidate_len = end - value;
        }
        pos += bytes;
    }
    return -EINVAL;
}

#define HISI_ATAG_SDK_VERSION 0x726d6d75
#define HISI_ATAG_CHIPTRIM 0x726d6d78

static char boot_sdk_version[64];
static u8 boot_chiptrim[16];
static size_t boot_chiptrim_size;

/* Commit optional information only after validating the entire tag list. */
static int __init hisi_tags_info(const u8 *data, size_t len)
{
	char version[sizeof(boot_sdk_version)] = {};
	u8 trim[sizeof(boot_chiptrim)] = {};
	size_t pos = 0, bytes, trim_size = 0;
	u32 words, tag;

	if (len < 8 || get_unaligned_le32(data + 4) != HISI_ATAG_CORE)
		return -EINVAL;
	while (len - pos >= 8) {
		words = get_unaligned_le32(data + pos);
		tag = get_unaligned_le32(data + pos + 4);
		if (!words) {
			if (tag)
				return -EINVAL;
			memcpy(boot_sdk_version, version, sizeof(version));
			memcpy(boot_chiptrim, trim, sizeof(trim));
			boot_chiptrim_size = trim_size;
			return 0;
		}
		if (words < 2 || words > (len - pos) / 4)
			return -EINVAL;
		bytes = (size_t)words * 4;
		if (tag == HISI_ATAG_SDK_VERSION) {
			size_t size = min(bytes - 8, sizeof(version));
			const u8 *end = memchr(data + pos + 8, 0, size);

			if (!end || end == data + pos + 8)
				return -EINVAL;
			memset(version, 0, sizeof(version));
			memcpy(version, data + pos + 8, end - (data + pos + 8));
		} else if (tag == HISI_ATAG_CHIPTRIM) {
			trim_size = min(bytes - 8, sizeof(trim));
			memcpy(trim, data + pos + 8, trim_size);
		}
		pos += bytes;
	}
	return -EINVAL;
}

int hisi_boot_sdk_version(char *buffer, size_t size)
{
	ssize_t ret;

	if (!buffer || !size)
		return -EINVAL;
	if (!boot_sdk_version[0])
		return -ENODATA;
	ret = strscpy(buffer, boot_sdk_version, size);
	return ret < 0 ? ret : 0;
}
EXPORT_SYMBOL_GPL(hisi_boot_sdk_version);

int hisi_boot_chiptrim(unsigned int index, u32 *value)
{
	if (!value)
		return -EINVAL;
	if (index >= boot_chiptrim_size / sizeof(u32))
		return -ENODATA;
	*value = get_unaligned_le32(boot_chiptrim + index * sizeof(u32));
	return 0;
}
EXPORT_SYMBOL_GPL(hisi_boot_chiptrim);

void __init hisi_capture_boot_mac(void)
{
	const void *tags;
	const char *command_line;
	size_t command_line_len;
	int ret;

	/* Only accept the known HiSTB ABI, never arbitrary firmware pointers. */
	if (!of_flat_dt_is_compatible(of_get_flat_dt_root(), "hisilicon,hi3798mv200") ||
	    boot_args[3] != HISI_TAG_ADDR)
		return;
	tags = early_memremap_ro(HISI_TAG_ADDR, HISI_TAG_LIMIT);
	if (!tags) {
		pr_warn("HiSTB: cannot map fastboot parameters for MAC address\n");
		return;
	}
	ret = hisi_tags_cmdline(tags, HISI_TAG_LIMIT,
                                &command_line, &command_line_len);
    if (!ret && IS_ENABLED(CONFIG_CMDLINE_FROM_BOOTLOADER)) {
        /* Debian 9 systemd needs the legacy hierarchy on this kernel. */
        const char *compat = " systemd.unified_cgroup_hierarchy=0";
        size_t compat_len = strlen(compat);

        if (strnstr(command_line, "systemd.unified_cgroup_hierarchy=",
                    command_line_len))
            compat_len = 0;
        if (command_line_len + compat_len < COMMAND_LINE_SIZE) {
            memcpy(boot_command_line, command_line, command_line_len);
            if (compat_len)
                memcpy(boot_command_line + command_line_len, compat,
                       compat_len + 1);
            else
                boot_command_line[command_line_len] = '\0';
            pr_info("HiSTB: using fastboot ATAG command line\n");
        } else {
            pr_warn("HiSTB: fastboot command line too long, using DT fallback\n");
        }
    } else if (ret != -ENOENT) {
        pr_warn("HiSTB: invalid fastboot command line (%d)\n", ret);
    }
	ret = hisi_tags_info(tags, HISI_TAG_LIMIT);
	if (ret)
		pr_warn("HiSTB: invalid optional boot information (%d)\n", ret);
	ret = hisi_tags_mac(tags, HISI_TAG_LIMIT, boot_mac);
	early_memunmap((void *)tags, HISI_TAG_LIMIT);
	if (!ret)
		boot_mac_valid = true;
	else
		pr_warn("HiSTB: no valid MAC in fastboot parameters (%d)\n", ret);
}

static int __init hisi_install_boot_mac(void)
{
	struct device_node *node;
	struct property *prop;
	int ret;

	if (!boot_mac_valid)
		return 0;
	node = of_find_node_by_path("ethernet0");
	if (!node)
		return -ENODEV;
	prop = kzalloc(sizeof(*prop), GFP_KERNEL);
	if (!prop) {
		ret = -ENOMEM;
		goto put_node;
	}
	prop->name = kstrdup("mac-address", GFP_KERNEL);
	prop->value = kmemdup(boot_mac, ETH_ALEN, GFP_KERNEL);
	prop->length = ETH_ALEN;
	if (!prop->name || !prop->value) {
		ret = -ENOMEM;
		goto free_prop;
	}
	ret = of_update_property(node, prop);
	if (!ret)
		goto put_node;
free_prop:
	kfree(prop->value);
	kfree(prop->name);
	kfree(prop);
put_node:
	of_node_put(node);
	if (ret)
		pr_warn("HiSTB: cannot install fastboot MAC address (%d)\n", ret);
	return ret;
}
/* Runs before arch_initcall_sync's OF platform device population. */
arch_initcall(hisi_install_boot_mac);

/* Read-only copy of the final kernel command line for the vendor OSAL ABI. */
size_t hisi_boot_cmdline(char *buffer, size_t size)
{
	size_t len = strlen(saved_command_line);

	if (size) {
		size_t count = min(len, size - 1);

		memcpy(buffer, saved_command_line, count);
		buffer[count] = '\0';
	}
	return len;
}
EXPORT_SYMBOL_GPL(hisi_boot_cmdline);
