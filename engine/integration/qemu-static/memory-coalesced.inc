/* Clipped coalesced MMIO registration and listener notifications.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
static bool lqemu_coalesced_clip(const FlatRange *range, const CoalescedMemoryRange *registration,
                                 hwaddr *address, hwaddr *length)
{
    Int128 start = int128_add(registration->addr.start,
        int128_sub(range->addr.start, int128_make64(range->offset_in_region)));
    Int128 end = int128_add(start, registration->addr.size);
    if (int128_le(end, range->addr.start) || int128_ge(start, addrrange_end(range->addr))) { return false; }
    start = int128_max(start, range->addr.start);
    end = int128_min(end, addrrange_end(range->addr));
    *address = int128_get64(start);
    *length = int128_get64(int128_sub(end, start));
    return true;
}

static void lqemu_coalesced_notify(FlatRange *range, AddressSpace *space,
                                   CoalescedMemoryRange *registration, bool adding)
{
    hwaddr address, length;
    if (!lqemu_coalesced_clip(range, registration, &address, &length)) { return; }
    if (adding) {
        MEMORY_LISTENER_UPDATE_REGION(range, space, Forward, coalesced_io_add, address, length);
    } else {
        MEMORY_LISTENER_UPDATE_REGION(range, space, Reverse, coalesced_io_del, address, length);
    }
}

static void lqemu_coalesced_all(FlatRange *range, AddressSpace *space, bool adding)
{
    CoalescedMemoryRange *registration;
    QTAILQ_FOREACH(registration, &range->mr->coalesced, link) {
        lqemu_coalesced_notify(range, space, registration, adding);
    }
}

static void lqemu_coalesced_replay(FlatRange *range, MemoryRegionSection *section,
                                   MemoryListener *listener, bool adding)
{
    CoalescedMemoryRange *registration;
    QTAILQ_FOREACH(registration, &range->mr->coalesced, link) {
        hwaddr address, length;
        if (!lqemu_coalesced_clip(range, registration, &address, &length)) { continue; }
        if (adding && listener->coalesced_io_add) {
            listener->coalesced_io_add(listener, section, address, length);
        } else if (!adding && listener->coalesced_io_del) {
            listener->coalesced_io_del(listener, section, address, length);
        }
    }
}

static void lqemu_coalesced_update(MemoryRegion *region, CoalescedMemoryRange *registration, bool adding)
{
    AddressSpace *space;
    QTAILQ_FOREACH(space, &address_spaces, address_spaces_link) {
        FlatView *view = address_space_get_flatview(space);
        for (unsigned index = 0; index < view->nr; index++) {
            FlatRange *range = &view->ranges[index];
            if (range->mr == region) { lqemu_coalesced_notify(range, space, registration, adding); }
        }
        flatview_unref(view);
    }
}

void memory_region_add_coalescing(MemoryRegion *region, hwaddr offset, uint64_t size)
{
    CoalescedMemoryRange *registration = g_new(CoalescedMemoryRange, 1);
    registration->addr = addrrange_make(int128_make64(offset), int128_make64(size));
    QTAILQ_INSERT_TAIL(&region->coalesced, registration, link);
    lqemu_coalesced_update(region, registration, true);
    region->flush_coalesced_mmio = true;
}

void memory_region_clear_coalescing(MemoryRegion *region)
{
    if (QTAILQ_EMPTY(&region->coalesced)) { return; }
    qemu_flush_coalesced_mmio_buffer();
    region->flush_coalesced_mmio = false;
    CoalescedMemoryRange *registration;
    while ((registration = QTAILQ_FIRST(&region->coalesced))) {
        QTAILQ_REMOVE(&region->coalesced, registration, link);
        lqemu_coalesced_update(region, registration, false);
        g_free(registration);
    }
}

void memory_region_set_coalescing(MemoryRegion *region)
{
    memory_region_clear_coalescing(region);
    memory_region_add_coalescing(region, 0, int128_get64(region->size));
}
void memory_region_set_flush_coalesced(MemoryRegion *region) { region->flush_coalesced_mmio = true; }
void memory_region_clear_flush_coalesced(MemoryRegion *region)
{
    qemu_flush_coalesced_mmio_buffer();
    if (QTAILQ_EMPTY(&region->coalesced)) { region->flush_coalesced_mmio = false; }
}
