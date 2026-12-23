/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/chip_memory.h"
#include <stdlib.h>
#include <string.h>
struct LqChipMemory {
    LqMemory *bus;
    uint32_t count;
    LqChipMemoryRegion *regions;
    void **allocations;
};
void lq_chip_memory_destroy(LqChipMemory *memory)
{
    if (!memory) return;
    lq_memory_destroy(memory->bus);
    for (uint32_t i = 0; i < memory->count; ++i)
        free(memory->allocations ? memory->allocations[i] : NULL);
    free(memory->allocations);
    free(memory->regions);
    free(memory);
}
static LqChipMemory *create(const LqChipView *view, bool mapped)
{
    uint32_t count = lq_chip_count(view, LQ_CHIP_MEMORY);
    if (!count) return NULL;
#if SIZE_MAX <= UINT32_MAX
    if (count > SIZE_MAX / sizeof(LqChipMemoryRegion)) return NULL;
#endif
    LqChipMemory *memory = calloc(1, sizeof(*memory));
    if (!memory) return NULL;
    memory->regions = calloc(count, sizeof(*memory->regions));
    if (!memory->regions) { free(memory); return NULL; }
    memory->count = count;
    memory->allocations = calloc(count, sizeof(void *));
    if (!memory->allocations) goto fail;
    if (mapped) {
        memory->bus = lq_memory_create();
        if (!memory->bus) goto fail;
    }
    /* Allocate owners first: alias order in the descriptor is irrelevant. */
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t *record = lq_chip_record(view, LQ_CHIP_MEMORY, i);
        LqChipMemoryRegion *region = &memory->regions[i];
        region->base = lq_chip_word(record, 1);
        region->size = lq_chip_word(record, 2);
        region->access = lq_chip_word(record, 3);
        region->kind = lq_chip_word(record, 4);
        if (!region->size || (mapped && region->base % 4096)) goto fail;
        if (region->kind == 4) continue;
        if (region->kind < 1 || region->kind > 3) goto fail;
        /* QEMU's transitional RAMBlock adapter needs page-aligned backing.
         * Retain the allocation base so destruction stays portable C11. */
        const uint64_t padded = ((uint64_t)region->size + 4095u) & ~UINT64_C(4095);
        if (padded > SIZE_MAX - 4095u) goto fail;
        memory->allocations[i] = malloc((size_t)padded + 4095u);
        if (!memory->allocations[i]) goto fail;
        region->host = (void *)(((uintptr_t)memory->allocations[i] + 4095u) & ~(uintptr_t)4095u);
        memset(region->host, region->kind == 1 ? 0 : 255, (size_t)padded);
        if (mapped && lq_memory_map_direct(memory->bus, region->base, region->size, region->host, region->access) != LQ_MEM_OK) goto fail;
    }
    for (uint32_t i = 0; i < count; ++i) {
        LqChipMemoryRegion *region = &memory->regions[i];
        if (region->kind != 4) continue;
        uint32_t target = lq_chip_word(lq_chip_record(view, LQ_CHIP_MEMORY, i), 5);
        if (target >= count) goto fail;
        LqChipMemoryRegion *owner = &memory->regions[target];
        if (owner->kind == 4 || region->size > owner->size || region->access != owner->access) goto fail;
        region->host = owner->host;
        if (mapped && lq_memory_map_alias(memory->bus, region->base, region->size, owner->base) != LQ_MEM_OK) goto fail;
    }
    return memory;
fail:
    lq_chip_memory_destroy(memory);
    return NULL;
}
LqChipMemory *lq_chip_memory_create(const LqChipView *view) { return create(view, true); }
LqChipMemory *lq_chip_memory_create_storage(const LqChipView *view) { return create(view, false); }
LqMemory *lq_chip_memory_bus(LqChipMemory *memory) { return memory ? memory->bus : NULL; }
uint32_t lq_chip_memory_count(const LqChipMemory *memory) { return memory ? memory->count : 0; }
const LqChipMemoryRegion *lq_chip_memory_region(const LqChipMemory *memory, uint32_t index)
{
    return memory && index < memory->count ? &memory->regions[index] : NULL;
}
LqMemStatus lq_chip_memory_load(LqChipMemory *memory, uint32_t address, const void *source, size_t size)
{
    if (!memory || !source || !size || size > UINT64_C(0x100000000) - address) return LQ_MEM_ARGUMENT;
    for (uint32_t i = 0; i < memory->count; ++i) {
        LqChipMemoryRegion *region = &memory->regions[i];
        if (address >= region->base && (uint64_t)address + size <= (uint64_t)region->base + region->size) {
            memmove((uint8_t *)region->host + (address - region->base), source, size);
            return LQ_MEM_OK;
        }
    }
    return LQ_MEM_UNMAPPED;
}
