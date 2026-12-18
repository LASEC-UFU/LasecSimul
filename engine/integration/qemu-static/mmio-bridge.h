/* Transitional TCG/QOM boundary; MCU implementation has no QEMU dependencies.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_MMIO_BRIDGE_H
#define LQEMU_MMIO_BRIDGE_H
#include "exec/memory.h"
bool lqemu_mmio_attach_dbgmcu(MemoryRegion *region);
typedef struct LqStorageBinding { const char *name; MemoryRegion *region; } LqStorageBinding;
bool lqemu_storage_map(MemoryRegion *address_space, Object *owner,
                        const LqStorageBinding *, unsigned count);
uintptr_t lqemu_storage_tlb_host(hwaddr physical, size_t bytes, uintptr_t legacy_host);
bool lqemu_sram_bitband(uint32_t target_base, hwaddr offset, uint64_t *value,
                        unsigned size, bool write, MemTxResult *result);
bool lqemu_mmio_owns(const MemoryRegion *region);
bool lqemu_mmio_force_generic(const MemoryRegion *region);
MemTxResult lqemu_mmio_read(hwaddr offset, uint64_t *value, MemOp operation, uint64_t cycle);
MemTxResult lqemu_mmio_write(hwaddr offset, uint64_t value, MemOp operation, uint64_t cycle);
void lqemu_mmio_shutdown(void);
/* -2: outside the owned region; -1: invalid range; 0: completed. */
int lqemu_mmio_debug(CPUState *cpu, hwaddr address, uint8_t *bytes, int length, bool write);
#endif
