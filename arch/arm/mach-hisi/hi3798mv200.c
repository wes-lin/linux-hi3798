// SPDX-License-Identifier: GPL-2.0-only
/*
 * HiSilicon Hi3798MV200 (Cortex-A53, AArch32) machine description
 *
 * The SoC runs Linux in 32-bit mode on Cortex-A53 cores. Firmware
 * provides PSCI 0.2 (SMC conduit) for SMP bring-up, CPU hotplug and
 * system reset, so almost everything is described by device tree.
 *
 * Copyright (c) 2025
 */

#include <linux/init.h>
#include <linux/of_platform.h>

#include <asm/mach/arch.h>

static const char *const hi3798mv200_compat[] __initconst = {
	"hisilicon,hi3798mv200",
	NULL,
};

DT_MACHINE_START(HI3798MV200, "HiSilicon Hi3798MV200 (Flattened Device Tree)")
	.dt_compat	= hi3798mv200_compat,
MACHINE_END
