/* Memory event registration storage and address-space notification.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
static void lqemu_event_notify(AddressSpace *space, const MemoryRegionIoeventfd *event, bool adding)
{
    MemoryRegionSection section = { .fv = address_space_to_flatview(space),
        .offset_within_address_space = int128_get64(event->addr.start), .size = event->addr.size };
    for (MemoryListener *observer = lqemu_listener_edge(space, adding); observer;
         observer = adding ? QTAILQ_PREV(observer, link_as) : QTAILQ_NEXT(observer, link_as)) {
        if (adding && observer->eventfd_add) {
            observer->eventfd_add(observer, &section, event->match_data, event->data, event->e);
        } else if (!adding && observer->eventfd_del) {
            observer->eventfd_del(observer, &section, event->match_data, event->data, event->e);
        }
    }
}

static void lqemu_events_refresh(AddressSpace *space)
{
    if (!space->ioeventfd_notifiers) { return; }
    FlatView *view = address_space_get_flatview(space);
    GArray *events = g_array_new(false, false, sizeof(MemoryRegionIoeventfd));
    for (unsigned index = 0; index < view->nr; index++) {
        FlatRange *range = &view->ranges[index];
        Int128 displacement = int128_sub(range->addr.start, int128_make64(range->offset_in_region));
        for (unsigned item = 0; item < range->mr->ioeventfd_nb; item++) {
            MemoryRegionIoeventfd projected = range->mr->ioeventfds[item];
            projected.addr.start = int128_add(projected.addr.start, displacement);
            if (lqemu_span_touches(range->addr, projected.addr)) { g_array_append_val(events, projected); }
        }
    }
    MemoryRegionIoeventfd *next = (MemoryRegionIoeventfd *)events->data;
    unsigned before = 0, after = 0;
    while (before < space->ioeventfd_nb || after < events->len) {
        int order = before == space->ioeventfd_nb ? 1 : after == events->len ? -1 :
            lqemu_event_compare(&space->ioeventfds[before], &next[after]);
        if (order < 0) { lqemu_event_notify(space, &space->ioeventfds[before++], false); }
        else if (order > 0) { lqemu_event_notify(space, &next[after++], true); }
        else { before++; after++; }
    }
    g_free(space->ioeventfds);
    space->ioeventfd_nb = events->len;
    space->ioeventfds = (MemoryRegionIoeventfd *)g_array_free(events, false);
    flatview_unref(view);
}

static MemoryRegionIoeventfd lqemu_event_key(MemoryRegion *region, hwaddr address,
    unsigned size, bool match, uint64_t data, EventNotifier *notifier)
{
    if (size) { lqemu_memory_endian(region, &data, size_memop(size) | MO_TE); }
    return (MemoryRegionIoeventfd) { .addr = lqemu_span(int128_make64(address), int128_make64(size)),
        .match_data = match, .data = data, .e = notifier };
}

void memory_region_add_eventfd(MemoryRegion *region, hwaddr address, unsigned size,
                                bool match, uint64_t data, EventNotifier *notifier)
{
    MemoryRegionIoeventfd key = lqemu_event_key(region, address, size, match, data, notifier);
    memory_region_transaction_begin();
    unsigned low = 0, high = region->ioeventfd_nb;
    while (low < high) {
        unsigned middle = low + (high - low) / 2;
        if (lqemu_event_compare(&key, &region->ioeventfds[middle]) < 0) { high = middle; }
        else { low = middle + 1; }
    }
    assert(region->ioeventfd_nb != UINT_MAX);
    region->ioeventfds = g_realloc_n(region->ioeventfds, (size_t)region->ioeventfd_nb + 1, sizeof(key));
    memmove(region->ioeventfds + low + 1, region->ioeventfds + low,
        (region->ioeventfd_nb - low) * sizeof(key));
    region->ioeventfds[low] = key;
    region->ioeventfd_nb++;
    ioeventfd_update_pending |= region->enabled;
    memory_region_transaction_commit();
}

void memory_region_del_eventfd(MemoryRegion *region, hwaddr address, unsigned size,
                                bool match, uint64_t data, EventNotifier *notifier)
{
    MemoryRegionIoeventfd key = lqemu_event_key(region, address, size, match, data, notifier);
    memory_region_transaction_begin();
    unsigned found = 0;
    while (found < region->ioeventfd_nb && !lqemu_event_matches(&key, &region->ioeventfds[found])) { found++; }
    assert(found < region->ioeventfd_nb);
    memmove(region->ioeventfds + found, region->ioeventfds + found + 1,
        (region->ioeventfd_nb - found - 1) * sizeof(key));
    region->ioeventfd_nb--;
    ioeventfd_update_pending |= region->enabled;
    memory_region_transaction_commit();
}
