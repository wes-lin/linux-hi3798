/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __ASM_HISI_BOOTPARAMS_H
#define __ASM_HISI_BOOTPARAMS_H

#include <linux/init.h>
#include <linux/errno.h>
#include <linux/types.h>

#ifdef CONFIG_HISTB_BOOT_MAC
void __init hisi_capture_boot_mac(void);
size_t hisi_boot_cmdline(char *buffer, size_t size);
int hisi_boot_sdk_version(char *buffer, size_t size);
int hisi_boot_chiptrim(unsigned int index, u32 *value);
#else
static inline void hisi_capture_boot_mac(void) { }
static inline size_t hisi_boot_cmdline(char *buffer, size_t size)
{ if (size) buffer[0] = 0; return 0; }
static inline int hisi_boot_sdk_version(char *buffer, size_t size) { return -ENODATA; }
static inline int hisi_boot_chiptrim(unsigned int index, u32 *value) { return -ENODATA; }
#endif

#endif
