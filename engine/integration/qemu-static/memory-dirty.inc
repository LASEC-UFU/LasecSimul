/* Region dirty-log policy and listener traversal for the LQEMU MCU profile.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * RAMBlock allocation and physical bitmap storage remain external backends.
 */

uint8_t memory_region_get_dirty_log_mask(MemoryRegion *region)
{
    unsigned flags = region->dirty_log_mask;
    bool ram = region->ram_block != NULL;

    if (global_dirty_tracking &&
        (memory_region_is_iommu(region) ||
         (ram && qemu_ram_is_migratable(region->ram_block)))) {
        flags |= BIT(DIRTY_MEMORY_MIGRATION);
    }
    if (ram && tcg_enabled()) {
        flags |= BIT(DIRTY_MEMORY_CODE);
    }
    return flags;
}

bool memory_region_is_logging(MemoryRegion *region, uint8_t client)
{
    return (memory_region_get_dirty_log_mask(region) & BIT(client)) != 0;
}

void memory_region_set_log(MemoryRegion *region, bool enable, unsigned client)
{
    bool was_active;

    assert(client == DIRTY_MEMORY_VGA);
    was_active = region->vga_logging_count != 0;
    region->vga_logging_count += enable ? 1 : -1;
    if (was_active != (region->vga_logging_count != 0)) {
        unsigned bit = BIT(client);
        memory_region_transaction_begin();
        region->dirty_log_mask &= ~bit;
        if (enable) {
            region->dirty_log_mask |= bit;
        }
        memory_region_update_pending |= region->enabled;
        memory_region_transaction_commit();
    }
}

/* A retained view spans all callbacks for one listener.  Walk listeners in
 * registration priority order; region callbacks take precedence over global
 * sync callbacks.  Clearing always uses coordinates relative to the region.
 */
static void lqemu_dirty_visit(MemoryRegion *region, bool clear,
                              hwaddr offset, hwaddr length, bool final)
{
    MemoryListener *observer;
    Int128 begin = int128_make64(offset);
    Int128 end = int128_add(begin, int128_make64(length));

    QTAILQ_FOREACH(observer, &memory_listeners, link) {
        bool sections = clear ? observer->log_clear != NULL
                              : observer->log_sync != NULL;
        if (sections) {
            FlatView *map = address_space_get_flatview(observer->address_space);
            for (unsigned index = 0; index < map->nr; index++) {
                FlatRange *range = &map->ranges[index];
                if (!range->dirty_log_mask || (region && range->mr != region)) {
                    continue;
                }
                MemoryRegionSection section = section_from_flat_range(range, map);
                if (clear) {
                    Int128 origin = int128_make64(section.offset_within_region);
                    Int128 first = int128_max(origin, begin);
                    Int128 limit = int128_min(int128_add(origin, section.size), end);
                    if (!int128_lt(first, limit)) {
                        continue;
                    }
                    section.offset_within_address_space +=
                        int128_get64(int128_sub(first, origin));
                    section.offset_within_region = int128_get64(first);
                    section.size = int128_sub(limit, first);
                    observer->log_clear(observer, &section);
                } else {
                    observer->log_sync(observer, &section);
                }
            }
            flatview_unref(map);
        } else if (!clear && observer->log_sync_global) {
            observer->log_sync_global(observer, final);
        }
        if (!clear && (sections || observer->log_sync_global)) {
            trace_memory_region_sync_dirty(region ? region->name : "(all)",
                                           observer->name, sections ? 0 : 1);
        }
    }
}

static void memory_region_sync_dirty_bitmap(MemoryRegion *region, bool final)
{
    lqemu_dirty_visit(region, false, 0, 0, final);
}

void memory_region_clear_dirty_bitmap(MemoryRegion *region, hwaddr offset,
                                      hwaddr length)
{
    lqemu_dirty_visit(region, true, offset, length, false);
}

void memory_region_set_dirty(MemoryRegion *region, hwaddr offset, hwaddr length)
{
    assert(region->ram_block);
    cpu_physical_memory_set_dirty_range(memory_region_get_ram_addr(region) + offset,
                                        length,
                                        memory_region_get_dirty_log_mask(region));
}

DirtyBitmapSnapshot *memory_region_snapshot_and_clear_dirty(MemoryRegion *region,
                                                            hwaddr offset,
                                                            hwaddr length,
                                                            unsigned client)
{
    DirtyBitmapSnapshot *image;

    assert(region->ram_block);
    memory_region_sync_dirty_bitmap(region, false);
    image = cpu_physical_memory_snapshot_and_clear_dirty(region, offset, length,
                                                        client);
    memory_global_after_dirty_log_sync();
    return image;
}

bool memory_region_snapshot_get_dirty(MemoryRegion *region,
                                      DirtyBitmapSnapshot *image,
                                      hwaddr offset, hwaddr length)
{
    assert(region->ram_block);
    return cpu_physical_memory_snapshot_get_dirty(image,
             memory_region_get_ram_addr(region) + offset, length);
}

void memory_region_reset_dirty(MemoryRegion *region, hwaddr offset,
                               hwaddr length, unsigned client)
{
    assert(region->ram_block);
    cpu_physical_memory_test_and_clear_dirty(
        memory_region_get_ram_addr(region) + offset, length, client);
}
