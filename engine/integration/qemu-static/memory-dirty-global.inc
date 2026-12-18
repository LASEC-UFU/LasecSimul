/* Global dirty-log lifecycle for the LQEMU MCU profile.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * The guest runstate notifier is an external service; no clock is sampled.
 */
static struct {
    unsigned pending;
    VMChangeStateEntry *resume;
} lqemu_dirty_global;

static void lqemu_dirty_global_publish(void)
{
    memory_region_transaction_begin();
    memory_region_update_pending = true;
    memory_region_transaction_commit();
}

static void lqemu_dirty_global_remove(unsigned reasons)
{
    assert(reasons && !(reasons & ~GLOBAL_DIRTY_MASK));
    assert((global_dirty_tracking & reasons) == reasons);
    global_dirty_tracking &= ~reasons;
    trace_global_dirty_changed(global_dirty_tracking);
    if (global_dirty_tracking == 0) {
        MemoryListener *observer;
        lqemu_dirty_global_publish();
        QTAILQ_FOREACH_REVERSE(observer, &memory_listeners, link) {
            if (observer->log_global_stop) {
                observer->log_global_stop(observer);
            }
        }
    }
}

/* Starting a reason can cancel its deferred stop.  Other pending reasons
 * are removed before evaluating the new request.  Each batch owns one hook.
 */
static void lqemu_dirty_global_drain(unsigned cancel)
{
    assert(lqemu_dirty_global.resume);
    unsigned remove = lqemu_dirty_global.pending & ~cancel;
    if (remove) {
        lqemu_dirty_global_remove(remove);
    }
    lqemu_dirty_global.pending = 0;
    qemu_del_vm_change_state_handler(lqemu_dirty_global.resume);
    lqemu_dirty_global.resume = NULL;
}

static void lqemu_dirty_global_resumed(void *opaque, bool running, RunState state)
{
    if (running) {
        lqemu_dirty_global_drain(0);
    }
}

static bool lqemu_dirty_global_enable(Error **errp)
{
    MemoryListener *observer;
    QTAILQ_FOREACH(observer, &memory_listeners, link) {
        if (!observer->log_global_start || observer->log_global_start(observer, errp)) {
            continue;
        }
        /* The failing observer owns its cleanup.  Unwind all earlier
         * observers in reverse order, including stop-only observers.
         */
        MemoryListener *previous = QTAILQ_PREV(observer, link);
        while (previous) {
            if (previous->log_global_stop) {
                previous->log_global_stop(previous);
            }
            previous = QTAILQ_PREV(previous, link);
        }
        return false;
    }
    return true;
}

bool memory_global_dirty_log_start(unsigned reasons, Error **errp)
{
    assert(reasons && !(reasons & ~GLOBAL_DIRTY_MASK));
    if (lqemu_dirty_global.resume) {
        lqemu_dirty_global_drain(reasons);
    }
    unsigned added = reasons & ~global_dirty_tracking;
    if (!added) {
        return true;
    }
    bool first = global_dirty_tracking == 0;
    global_dirty_tracking |= added;
    trace_global_dirty_changed(global_dirty_tracking);
    if (first) {
        if (!lqemu_dirty_global_enable(errp)) {
            global_dirty_tracking &= ~added;
            trace_global_dirty_changed(global_dirty_tracking);
            return false;
        }
        lqemu_dirty_global_publish();
    }
    return true;
}

void memory_global_dirty_log_stop(unsigned reasons)
{
    if (runstate_is_running()) {
        lqemu_dirty_global_remove(reasons);
    } else {
        lqemu_dirty_global.pending |= reasons;
        if (!lqemu_dirty_global.resume) {
            lqemu_dirty_global.resume = qemu_add_vm_change_state_handler(
                lqemu_dirty_global_resumed, NULL);
        }
    }
}

void memory_global_dirty_log_sync(bool final)
{
    memory_region_sync_dirty_bitmap(NULL, final);
}

void memory_global_after_dirty_log_sync(void)
{
    MemoryListener *observer;
    QTAILQ_FOREACH(observer, &memory_listeners, link) {
        if (observer->log_global_after_sync) {
            observer->log_global_after_sync(observer);
        }
    }
}
