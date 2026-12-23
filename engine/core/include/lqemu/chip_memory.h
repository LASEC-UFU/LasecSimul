/* Descriptor-owned physical storage. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_CHIP_MEMORY_H
#define LQEMU_CHIP_MEMORY_H
#include "lqemu/chip.h"
#include "lqemu/memory.h"
typedef struct LqChipMemory LqChipMemory;
typedef struct LqChipMemoryRegion {
    uint32_t base, size, access, kind;
    void *host;
} LqChipMemoryRegion;
/* RAM starts zeroed; ROM/flash erased (0xff). Aliases share backing storage.
 * Only page-aligned direct regions are supported by the current MCU bus.
 * Descriptor bytes are not retained. Failure releases the entire partial map. */
LqChipMemory *lq_chip_memory_create(const LqChipView *);
/* Cold storage only: supports byte-granular bases, including Harvard-tagged
 * SRAM. Keeps the same allocation/reset/alias ownership but creates no bus;
 * lq_chip_memory_bus() returns NULL. Does not expand the mapped bus capability. */
LqChipMemory *lq_chip_memory_create_storage(const LqChipView *);
void lq_chip_memory_destroy(LqChipMemory *);
LqMemory *lq_chip_memory_bus(LqChipMemory *);
uint32_t lq_chip_memory_count(const LqChipMemory *);
const LqChipMemoryRegion *lq_chip_memory_region(const LqChipMemory *, uint32_t index);
/* Cold-path firmware/ROM provisioning, including read-only storage. Must fit
 * entirely in one mapped region. Guest writes still honor descriptor access. */
LqMemStatus lq_chip_memory_load(LqChipMemory *, uint32_t address, const void *, size_t size);
#endif
