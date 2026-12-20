/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_DEBUG_MEMORY_H
#define LQEMU_TCG_DEBUG_MEMORY_H
#include "qemu/typedefs.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Non-v8 Cortex-M physical debug access, on its owner under BQL between
 * slices. Preflights the complete range without invoking MMIO or IOMMU.
 * Ordinary RAM, ROM and active ROMD backing are supported, including debug
 * writes to ROM with TCG invalidation/dirty tracking. Device/protected/
 * discard-managed RAM and unsupported mappings are rejected. On rejection,
 * guest memory and the caller's read buffer remain unchanged. The caller
 * owns a valid host buffer and keeps CPU/address-space objects alive.
 */
int lq_tcg_arm_debug_memory(CPUState *cpu, uint32_t address, void *buffer,
                            size_t length, bool write);
/* Same owner/context/range policy as debug access. Preflights the entire
 * range, then invalidates translated code by RAMBlock offsets (including
 * aliases), never by guest addresses. No memory writes or MMIO callbacks;
 * caller owns synchronization and dirty tracking for its backing writes.
 */
int lq_tcg_arm_invalidate(CPUState *cpu, uint32_t address, size_t length);
#endif
