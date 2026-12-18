/* Typed memory-listener notifications for the LQEMU MCU profile.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Callers retain the views represented by these borrowed sections.
 */
typedef enum LqemuRegionNotice {
    LQEMU_REGION_ADD, LQEMU_REGION_REMOVE, LQEMU_REGION_KEEP,
    LQEMU_LOG_BEGIN, LQEMU_LOG_END,
} LqemuRegionNotice;

static MemoryListener *lqemu_listener_edge(AddressSpace *space, bool reverse)
{
    return reverse ? QTAILQ_LAST(&space->listeners) : QTAILQ_FIRST(&space->listeners);
}

static void lqemu_notify_region(AddressSpace *space, const FlatRange *range,
                                 LqemuRegionNotice notice, unsigned before,
                                 unsigned after)
{
    bool reverse = notice == LQEMU_REGION_REMOVE || notice == LQEMU_LOG_END;
    MemoryRegionSection section = lqemu_section(range, address_space_to_flatview(space));
    for (MemoryListener *observer = lqemu_listener_edge(space, reverse); observer;
         observer = reverse ? QTAILQ_PREV(observer, link_as) : QTAILQ_NEXT(observer, link_as)) {
        switch (notice) {
        case LQEMU_REGION_ADD:
            if (observer->region_add) { observer->region_add(observer, &section); }
            break;
        case LQEMU_REGION_REMOVE:
            if (observer->region_del) { observer->region_del(observer, &section); }
            break;
        case LQEMU_REGION_KEEP:
            if (observer->region_nop) { observer->region_nop(observer, &section); }
            break;
        case LQEMU_LOG_BEGIN:
            if (observer->log_start) { observer->log_start(observer, &section, before, after); }
            break;
        case LQEMU_LOG_END:
            if (observer->log_stop) { observer->log_stop(observer, &section, before, after); }
            break;
        default:
            g_assert_not_reached();
        }
    }
}

static void lqemu_notify_coalesced(AddressSpace *space, const FlatRange *range,
                                    bool adding, hwaddr address, hwaddr length)
{
    MemoryRegionSection section = lqemu_section(range, address_space_to_flatview(space));
    bool reverse = !adding;
    for (MemoryListener *observer = lqemu_listener_edge(space, reverse); observer;
         observer = reverse ? QTAILQ_PREV(observer, link_as) : QTAILQ_NEXT(observer, link_as)) {
        if (adding && observer->coalesced_io_add) {
            observer->coalesced_io_add(observer, &section, address, length);
        } else if (!adding && observer->coalesced_io_del) {
            observer->coalesced_io_del(observer, &section, address, length);
        }
    }
}

static void lqemu_notify_transaction(bool begin)
{
    MemoryListener *observer;
    QTAILQ_FOREACH(observer, &memory_listeners, link) {
        void (*callback)(MemoryListener *) = begin ? observer->begin : observer->commit;
        if (callback) { callback(observer); }
    }
}
