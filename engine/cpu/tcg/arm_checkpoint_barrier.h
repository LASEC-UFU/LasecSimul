/* Private pre-MMIO entry; no ARM device layout in generic memory helpers.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_CHECKPOINT_BARRIER_H
#define LQEMU_TCG_ARM_CHECKPOINT_BARRIER_H
#include "qemu/typedefs.h"
#include <stdint.h>
void lq_tcg_arm_checkpoint_before_mmio(CPUState *,uintptr_t return_address);
#endif
