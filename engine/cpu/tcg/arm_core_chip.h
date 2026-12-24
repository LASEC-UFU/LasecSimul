/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_CORE_CHIP_H
#define LQEMU_TCG_ARM_CORE_CHIP_H
#include "arm_core.h"
#include <stddef.h>
/* Validate/copy v3 descriptor CPU metadata into a native bootstrap plan. Does
 * not retain descriptor storage. The owned cortex-m4f/armv7em and
 * cortex-m3/armv7m profiles map to explicit native classes; no native QOM
 * type or board name is read from the file.
 * Missing priority metadata and older formats are refused, never defaulted.
 * No graph writes on config refusal. Out is independent caller storage. */
int lq_tcg_arm_core_config_image(const void *, size_t, LqTcgArmCoreConfig *);
/* Same construction/lifetime context as arm_core_realize; metadata validation
 * precedes any native graph mutation. This is not public engine.create yet. */
int lq_tcg_arm_core_realize_image(LqTcgArmCore *, const void *, size_t, Error **);
#endif
