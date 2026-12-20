/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "target/arm/cpu.h"
#include "exec/address-spaces.h"
#include "exec/exec-all.h"
#include "qemu/main-loop.h"
#include "debug_memory.h"

static bool direct_range(AddressSpace *space, uint32_t address, size_t length)
{
    uint64_t at = address, end = at + length;
    while (at < end) {
        MemoryRegionSection section = memory_region_find(space->root, at, end - at);
        MemoryRegion *region = section.mr;
        bool allowed = region && section.offset_within_address_space == at &&
            int128_gt(section.size, int128_zero()) && region->ram_block &&
            !region->is_iommu && (memory_region_is_ram(region) || memory_region_is_romd(region)) &&
            !memory_region_is_ram_device(region) && !memory_region_is_protected(region) &&
            !memory_region_has_guest_memfd(region) && !memory_region_get_ram_discard_manager(region);
        uint64_t extent = allowed ? int128_get64(section.size) : 0;
        if (region) {
            memory_region_unref(region);
        }
        if (!allowed || !extent || extent > end - at) {
            return false;
        }
        at += extent;
    }
    return true;
}

int lq_tcg_arm_debug_memory(CPUState *cpu, uint32_t address, void *buffer,
                            size_t length, bool write)
{
    if (!cpu || current_cpu != cpu || !qemu_cpu_is_self(cpu) || !bql_locked() ||
        qatomic_read(&cpu->running) || !object_dynamic_cast(OBJECT(cpu), TYPE_ARM_CPU) ||
        (!buffer && length) || (uint64_t)length > UINT64_C(0x100000000) - address) {
        return -EINVAL;
    }
    ARMCPU *arm = ARM_CPU(cpu);
    if (!arm_feature(&arm->env, ARM_FEATURE_M) || arm_feature(&arm->env, ARM_FEATURE_V8) ||
        !cpu->cpu_ases || cpu->num_ases != 1) {
        return -ENOTSUP;
    }
    AddressSpace *space = cpu_get_address_space(cpu, 0);
    if (!space || !space->root || !direct_range(space, address, length)) {
        return -ENXIO;
    }
    if (!length) {
        return 0;
    }
    uint8_t *staging = g_try_malloc(length);
    if (!staging) {
        return -ENOMEM;
    }
    MemTxResult result;
    if (write) {
        memcpy(staging, buffer, length);
        result = address_space_write_rom(space, address, MEMTXATTRS_UNSPECIFIED, staging, length);
    } else {
        result = address_space_read(space, address, MEMTXATTRS_UNSPECIFIED, staging, length);
        if (result == MEMTX_OK) {
            memcpy(buffer, staging, length);
        }
    }
    g_free(staging);
    return result == MEMTX_OK ? 0 : -EIO;
}

int lq_tcg_arm_invalidate(CPUState *cpu, uint32_t address, size_t length)
{
    if (!cpu || current_cpu != cpu || !qemu_cpu_is_self(cpu) || !bql_locked() ||
        qatomic_read(&cpu->running) || !object_dynamic_cast(OBJECT(cpu), TYPE_ARM_CPU) ||
        (uint64_t)length > UINT64_C(0x100000000) - address) {
        return -EINVAL;
    }
    ARMCPU *arm = ARM_CPU(cpu);
    if (!arm_feature(&arm->env, ARM_FEATURE_M) || arm_feature(&arm->env, ARM_FEATURE_V8) ||
        !cpu->cpu_ases || cpu->num_ases != 1) {
        return -ENOTSUP;
    }
    AddressSpace *space = cpu_get_address_space(cpu, 0);
    if (!space || !space->root || !direct_range(space, address, length)) {
        return -ENXIO;
    }
    uint64_t at = address, end = at + length;
    while (at < end) {
        MemoryRegionSection section = memory_region_find(space->root, at, end - at);
        uint64_t extent = int128_get64(section.size);
        ram_addr_t backing = memory_region_get_ram_addr(section.mr) + section.offset_within_region;
        tb_invalidate_phys_range(backing, backing + extent - 1);
        memory_region_unref(section.mr);
        at += extent;
    }
    return 0;
}
