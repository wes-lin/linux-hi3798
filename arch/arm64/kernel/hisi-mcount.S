/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * HiSTB's generated algorithm assembly contains GCC -pg call sites. These
 * are not part of the 6.12 patchable-function-entry tracing ABI. Preserve
 * the legacy untraced entry semantics used by entry-ftrace.S: return without
 * modifying registers. This does not add algorithm or hardware emulation.
 */
#include <linux/export.h>
#include <linux/linkage.h>

SYM_FUNC_START(_mcount)
	ret
SYM_FUNC_END(_mcount)
EXPORT_SYMBOL(_mcount)
