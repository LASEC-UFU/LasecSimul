/* Public MMIO dispatch over the owned access engine and acceptance policy.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
MemTxResult memory_region_dispatch_read(MemoryRegion *region, hwaddr address,
                                        uint64_t *value, MemOp operation, MemTxAttrs attrs)
{
    memory_region_devices_changed();
    if (region->alias) {
        return memory_region_dispatch_read(region->alias, region->alias_offset + address, value, operation, attrs);
    }
    unsigned size = memop_size(operation);
    if (!memory_region_access_valid(region, address, size, false, attrs)) {
        *value = lqemu_unassigned_read(region, address, size);
        return MEMTX_DECODE_ERROR;
    }
    *value = 0;
    MemTxResult result = lqemu_memory_chunks(region, address, value, size, attrs, false);
    lqemu_memory_endian(region, value, operation);
    return result;
}

static bool lqemu_dispatch_event(MemoryRegion *region, hwaddr address, uint64_t value, unsigned size)
{
    MemoryRegionIoeventfd query = { .addr = addrrange_make(int128_make64(address), int128_make64(size)), .data = value };
    for (unsigned index = 0; index < region->ioeventfd_nb; index++) {
        query.match_data = region->ioeventfds[index].match_data;
        query.e = region->ioeventfds[index].e;
        if (lqemu_event_matches(&query, &region->ioeventfds[index])) {
            event_notifier_set(query.e);
            return true;
        }
    }
    return false;
}
MemTxResult memory_region_dispatch_write(MemoryRegion *region, hwaddr address,
                                         uint64_t value, MemOp operation, MemTxAttrs attrs)
{
    memory_region_devices_changed();
    if (region->alias) {
        return memory_region_dispatch_write(region->alias, region->alias_offset + address, value, operation, attrs);
    }
    unsigned size = memop_size(operation);
    if (!memory_region_access_valid(region, address, size, true, attrs)) {
        lqemu_unassigned_write(region, address, value, size);
        return MEMTX_DECODE_ERROR;
    }
    lqemu_memory_endian(region, &value, operation);
    if (!kvm_enabled() && lqemu_dispatch_event(region, address, value, size)) { return MEMTX_OK; }
    return lqemu_memory_chunks(region, address, &value, size, attrs, true);
}
