/* Region-facing RAM services for the LQEMU MCU profile.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Physical allocation, host mappings and VMState registration are external.
 */
static MemoryRegion *lqemu_ram_target(MemoryRegion *region, uint64_t *offset)
{
    while (region->alias != NULL) {
        if (offset) {
            *offset += region->alias_offset;
        }
        region = region->alias;
    }
    return region;
}

int memory_region_get_fd(MemoryRegion *region)
{
    RCU_READ_LOCK_GUARD();
    return lqemu_ram_target(region, NULL)->ram_block->fd;
}

void *memory_region_get_ram_ptr(MemoryRegion *region)
{
    uint64_t displacement = 0;
    RCU_READ_LOCK_GUARD();
    MemoryRegion *target = lqemu_ram_target(region, &displacement);
    assert(target->ram_block);
    return qemu_map_ram_ptr(target->ram_block, displacement);
}

MemoryRegion *memory_region_from_host(void *pointer, ram_addr_t *offset)
{
    RAMBlock *allocation = qemu_ram_block_from_host(pointer, false, offset);
    return allocation ? allocation->mr : NULL;
}

ram_addr_t memory_region_get_ram_addr(MemoryRegion *region)
{
    return region->ram_block ? region->ram_block->offset : RAM_ADDR_INVALID;
}

void memory_region_ram_resize(MemoryRegion *region, ram_addr_t length,
                              Error **errp)
{
    assert(region->ram_block);
    qemu_ram_resize(region->ram_block, length, errp);
}

void memory_region_msync(MemoryRegion *region, hwaddr offset, hwaddr length)
{
    if (region->ram_block != NULL) {
        qemu_ram_msync(region->ram_block, offset, length);
    }
}

void memory_region_writeback(MemoryRegion *region, hwaddr offset, hwaddr length)
{
    if (region->dirty_log_mask != 0) {
        memory_region_msync(region, offset, length);
    }
}

/* Only successfully allocated regions acquire a VMState identity.  The
 * registration backend requires a DeviceState owner (or no owner).
 */
static bool lqemu_ram_register(MemoryRegion *region, Object *owner, bool ready)
{
    if (ready) {
        vmstate_register_ram(region, DEVICE(owner));
    }
    return ready;
}

bool memory_region_init_ram(MemoryRegion *region, Object *owner,
                            const char *name, uint64_t length, Error **errp)
{
    return lqemu_ram_register(region, owner,
        memory_region_init_ram_nomigrate(region, owner, name, length, errp));
}

bool memory_region_init_ram_guest_memfd(MemoryRegion *region, Object *owner,
                                        const char *name, uint64_t length,
                                        Error **errp)
{
    return lqemu_ram_register(region, owner,
        memory_region_init_ram_flags_nomigrate(region, owner, name, length,
                                               RAM_GUEST_MEMFD, errp));
}

bool memory_region_init_rom(MemoryRegion *region, Object *owner,
                            const char *name, uint64_t length, Error **errp)
{
    return lqemu_ram_register(region, owner,
        memory_region_init_rom_nomigrate(region, owner, name, length, errp));
}

bool memory_region_init_rom_device(MemoryRegion *region, Object *owner,
                                   const MemoryRegionOps *ops, void *opaque,
                                   const char *name, uint64_t length,
                                   Error **errp)
{
    return lqemu_ram_register(region, owner,
        memory_region_init_rom_device_nomigrate(region, owner, ops, opaque,
                                                name, length, errp));
}
