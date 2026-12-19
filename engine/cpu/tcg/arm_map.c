/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "arm_map.h"
#include "target/arm/internals.h"
#include "exec/exec-all.h"
#include "hw/core/tcg-cpu-ops.h"
#include "exec/tb-flush.h"
#include "qemu/main-loop.h"
#include "qemu/module.h"

#define TYPE_LQ_TCG_MAPPING "lqemu-tcg-arm-mapping"
struct LqTcgArmMapping {
    Object parent;
    MemoryRegion mr;
    LqTcgHostRegion io_region;
    uint32_t base, size;
    unsigned access;
    struct LqTcgArmMapping *next;
};
static __thread LqTcgArmMap *owner_maps;

static void register_mapping_type(void)
{
    static const TypeInfo info = {
        .name = TYPE_LQ_TCG_MAPPING, .parent = TYPE_OBJECT,
        .instance_size = sizeof(LqTcgArmMapping),
    };
    type_register_static(&info);
}
type_init(register_mapping_type)

static bool owner(LqTcgArmMap *map)
{
    CPUState *cpu = map && map->io ? map->io->cpu : NULL;
    return cpu && current_cpu == cpu && qemu_cpu_is_self(cpu) &&
           bql_locked() && !qatomic_read(&cpu->running) && !map->io->active;
}

int lq_tcg_arm_map_init(LqTcgArmMap *map, LqTcgHostIo *io)
{
    LqTcgArmMap candidate = {.io = io};
    if (!map || !owner(&candidate) || map->registered) {
        return -EINVAL;
    }
    CPUState *cpu = io->cpu;
    if (!object_dynamic_cast(OBJECT(cpu), TYPE_ARM_CPU) ||
        !arm_feature(&ARM_CPU(cpu)->env, ARM_FEATURE_M) ||
        !arm_feature(&ARM_CPU(cpu)->env, ARM_FEATURE_V7) ||
        !arm_feature(&ARM_CPU(cpu)->env, ARM_FEATURE_M_MAIN) ||
        arm_feature(&ARM_CPU(cpu)->env, ARM_FEATURE_V8) ||
        cpu->num_ases != 1 || !cpu->cpu_ases || !cpu->cc->tcg_ops ||
        cpu->cc->tcg_ops->tlb_fill_align != lq_tcg_arm_map_tlb_fill) {
        return -ENOTSUP;
    }
    for (LqTcgArmMap *at = owner_maps; at; at = at->next) {
        if (at->io->cpu == cpu) {
            return -EEXIST;
        }
    }
    candidate.root = cpu_get_address_space(cpu, 0)->root;
    candidate.registered = true;
    candidate.next = owner_maps;
    *map = candidate;
    owner_maps = map;
    return 0;
}

int lq_tcg_arm_map_add(LqTcgArmMap *map, uint32_t base, uint32_t size,
                      void *host, unsigned access)
{
    if (!owner(map) || !map->registered || !size || !access || (access & ~7u) ||
        (uint64_t)base + size > (UINT64_C(1) << 32) ||
        (!host && (access & LQ_ACCESS_EXEC))) {
        return -EINVAL;
    }
    MemoryRegionSection section = memory_region_find(map->root, base, size);
    if (section.mr) {
        memory_region_unref(section.mr);
        return -EEXIST;
    }
    LqTcgArmMapping *region = (void *)object_new(TYPE_LQ_TCG_MAPPING);
    region->base = base;
    region->size = size;
    region->access = access;
    if (host) {
        memory_region_init_ram_ptr(&region->mr, OBJECT(region), "backing", size, host);
        memory_region_set_readonly(&region->mr, !(access & LQ_ACCESS_WRITE));
    } else {
        bool ok = lq_tcg_host_region_init(&region->io_region, map->io, base, size, access);
        assert(ok);
        memory_region_init_io(&region->mr, OBJECT(region), &lq_tcg_host_region_ops,
                               &region->io_region, "mmio", size);
    }
    region->next = map->regions;
    map->regions = region;
    memory_region_add_subregion(map->root, base, &region->mr);
    tlb_flush(map->io->cpu);
    tb_flush(map->io->cpu);
    return 0;
}

int lq_tcg_arm_map_remove(LqTcgArmMap *map, uint32_t base)
{
    if (!owner(map) || !map->registered) {
        return -EINVAL;
    }
    LqTcgArmMapping **link = &map->regions;
    while (*link && (*link)->base != base) {
        link = &(*link)->next;
    }
    if (!*link) {
        return -ENOENT;
    }
    LqTcgArmMapping *region = *link;
    *link = region->next;
    memory_region_del_subregion(map->root, &region->mr);
    tlb_flush(map->io->cpu);
    tb_flush(map->io->cpu);
    object_unref(OBJECT(region));
    return 0;
}

int lq_tcg_arm_map_destroy(LqTcgArmMap *map)
{
    if (!owner(map) || !map->registered) {
        return -EINVAL;
    }
    while (map->regions) {
        int status = lq_tcg_arm_map_remove(map, map->regions->base);
        assert(!status);
    }
    LqTcgArmMap **link = &owner_maps;
    while (*link != map) {
        assert(*link);
        link = &(*link)->next;
    }
    *link = map->next;
    *map = (LqTcgArmMap) {0};
    return 0;
}

bool __real_arm_cpu_tlb_fill_align(CPUState *, CPUTLBEntryFull *, vaddr,
                                  MMUAccessType, int, MemOp, int, bool, uintptr_t);

bool lq_tcg_arm_map_tlb_fill(CPUState *cpu, CPUTLBEntryFull *out, vaddr address,
                            MMUAccessType access, int mmu_idx, MemOp memop,
                            int size, bool probe, uintptr_t ra)
{
    if (!__real_arm_cpu_tlb_fill_align(cpu, out, address, access, mmu_idx,
                                      memop, size, probe, ra)) {
        return false;
    }
    LqTcgArmMap *map = owner_maps;
    while (map && map->io->cpu != cpu) {
        map = map->next;
    }
    if (!map) {
        return true;
    }
    uint64_t start = out->phys_addr, end = start + MAX(size, 1);
    uint64_t page = start & TARGET_PAGE_MASK, page_end = page + TARGET_PAGE_SIZE;
    unsigned permissions = 7;
    unsigned needed = access == MMU_INST_FETCH ? LQ_ACCESS_EXEC :
                      access == MMU_DATA_STORE ? LQ_ACCESS_WRITE : LQ_ACCESS_READ;
    bool partial = false;
    for (LqTcgArmMapping *region = map->regions; region; region = region->next) {
        uint64_t limit = (uint64_t)region->base + region->size;
        if (region->base < page_end && limit > page &&
            (region->base > page || limit < page_end)) {
            partial = true;
        }
        if (region->base < end && limit > start) {
            permissions &= region->access;
            if (!(region->access & needed)) {
                if (probe) {
                    return false;
                }
                lq_tcg_arm_map_permission_fault(cpu, address, access, mmu_idx, ra);
            }
        }
    }
    out->prot &= permissions;
    if (partial) {
        out->lg_page_size = 0;
    }
    return true;
}
