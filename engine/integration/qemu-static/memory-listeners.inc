/* Listener membership and replay of retained physical views.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
static void lqemu_listener_replay(MemoryListener *listener, bool joining)
{
    AddressSpace *space = listener->address_space;
    if (listener->begin) { listener->begin(listener); }
    if (joining && global_dirty_tracking && listener->log_global_start) {
        listener->log_global_start(listener, &error_abort);
    }
    FlatView *view = address_space_get_flatview(space);
    for (unsigned index = 0; index < view->nr; index++) {
        FlatRange *range = &view->ranges[index];
        MemoryRegionSection section = section_from_flat_range(range, view);
        if (joining) {
            if (listener->region_add) { listener->region_add(listener, &section); }
            lqemu_coalesced_replay(range, &section, listener, true);
            if (range->dirty_log_mask && listener->log_start) {
                listener->log_start(listener, &section, 0, range->dirty_log_mask);
            }
        } else {
            if (range->dirty_log_mask && listener->log_stop) {
                listener->log_stop(listener, &section, range->dirty_log_mask, 0);
            }
            lqemu_coalesced_replay(range, &section, listener, false);
            if (listener->region_del) { listener->region_del(listener, &section); }
        }
    }
    for (unsigned index = 0; index < space->ioeventfd_nb; index++) {
        MemoryRegionIoeventfd *event = &space->ioeventfds[index];
        MemoryRegionSection section = { .fv = view,
            .offset_within_address_space = int128_get64(event->addr.start), .size = event->addr.size };
        if (joining) {
            if (listener->eventfd_add) {
                listener->eventfd_add(listener, &section, event->match_data, event->data, event->e);
            }
        } else if (listener->eventfd_del) {
            listener->eventfd_del(listener, &section, event->match_data, event->data, event->e);
        }
    }
    if (listener->commit) { listener->commit(listener); }
    flatview_unref(view);
}

void memory_listener_register(MemoryListener *listener, AddressSpace *space)
{
    assert(!(listener->log_sync && listener->log_sync_global));
    listener->address_space = space;
    /* Insert after the last equal priority: registration order breaks ties. */
    MemoryListener *previous = QTAILQ_LAST(&memory_listeners);
    while (previous && previous->priority > listener->priority) {
        previous = QTAILQ_PREV(previous, link);
    }
    if (previous) { QTAILQ_INSERT_AFTER(&memory_listeners, previous, listener, link); }
    else { QTAILQ_INSERT_HEAD(&memory_listeners, listener, link); }
    previous = QTAILQ_LAST(&space->listeners);
    while (previous && previous->priority > listener->priority) {
        previous = QTAILQ_PREV(previous, link_as);
    }
    if (previous) { QTAILQ_INSERT_AFTER(&space->listeners, previous, listener, link_as); }
    else { QTAILQ_INSERT_HEAD(&space->listeners, listener, link_as); }
    lqemu_listener_replay(listener, true);
    if (listener->eventfd_add || listener->eventfd_del) { space->ioeventfd_notifiers++; }
}

void memory_listener_unregister(MemoryListener *listener)
{
    AddressSpace *space = listener->address_space;
    if (!space) { return; }
    if (listener->eventfd_add || listener->eventfd_del) { space->ioeventfd_notifiers--; }
    lqemu_listener_replay(listener, false);
    QTAILQ_REMOVE(&space->listeners, listener, link_as);
    QTAILQ_REMOVE(&memory_listeners, listener, link);
    listener->address_space = NULL;
}

void address_space_remove_listeners(AddressSpace *space)
{
    MemoryListener *first;
    while ((first = QTAILQ_FIRST(&space->listeners))) { memory_listener_unregister(first); }
}
