/* Validate and export an IOMMU translation into physical RAM.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Caller holds RCU; physical address lookup and RAM storage remain backends.
 */
bool memory_get_xlat_addr(IOMMUTLBEntry *entry, void **host,
                          ram_addr_t *physical, bool *read_only,
                          bool *has_discard, Error **errp)
{
    hwaddr offset;
    hwaddr extent = entry->addr_mask + 1;
    bool write = (entry->perm & IOMMU_WO) != 0;
    if (has_discard) {
        *has_discard = false;
    }
    MemoryRegion *region = address_space_translate(&address_space_memory,
        entry->translated_addr, &offset, &extent, write, MEMTXATTRS_UNSPECIFIED);
    if (!memory_region_is_ram(region)) {
        error_setg(errp, "iommu map to non memory area %" HWADDR_PRIx, offset);
        return false;
    }
    RamDiscardManager *manager = memory_region_get_ram_discard_manager(region);
    if (manager != NULL) {
        MemoryRegionSection range = { .mr = region,
            .offset_within_region = offset, .size = int128_make64(extent) };
        if (has_discard) {
            *has_discard = true;
        }
        if (!ram_discard_manager_is_populated(manager, &range)) {
            error_setg(errp, "iommu map to discarded memory (e.g., unplugged"
                       " via virtio-mem): %" HWADDR_PRIx, entry->translated_addr);
            return false;
        }
    }
    if ((extent & entry->addr_mask) != 0) {
        error_setg(errp, "iommu has granularity incompatible with target AS");
        return false;
    }
    if (host) {
        *host = (uint8_t *)memory_region_get_ram_ptr(region) + offset;
    }
    if (physical) {
        *physical = memory_region_get_ram_addr(region) + offset;
    }
    if (read_only) {
        *read_only = !write || region->readonly;
    }
    return true;
}
