/* Private pre-MMIO entry; no ARM device layout in generic memory helpers.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_CHECKPOINT_BARRIER_H
#define LQEMU_TCG_ARM_CHECKPOINT_BARRIER_H
#include "qemu/typedefs.h"
#include <stdint.h>
void lq_tcg_arm_checkpoint_before_mmio(CPUState *,uintptr_t return_address);
/* Exception helpers use address_space operations rather than translated CPU
 * MMIO helpers. Call before those operations acquire memory-dispatch guards.
 * Only fully captured direct backing may bypass this barrier. */
void lq_tcg_arm_checkpoint_before_helper_memory(CPUState *,uint64_t address,unsigned size);
/* True only inside an owner guest run with no active checkpoint. The native
 * owner cannot begin/resolve a checkpoint while CPUState::running is set. */
bool lq_tcg_arm_checkpoint_frame_excluded(CPUState *);
#endif
