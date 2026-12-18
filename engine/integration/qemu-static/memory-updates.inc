/* Ordered view deltas and batched physical-map updates.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
static unsigned lqemu_update_depth;
static void lqemu_view_cache_rebuild(void);
static void lqemu_view_publish(AddressSpace *space);

static bool lqemu_same_mapping(const FlatRange *left, const FlatRange *right)
{
    return left->mr == right->mr &&
        int128_eq(left->addr.start, right->addr.start) &&
        int128_eq(left->addr.size, right->addr.size) &&
        left->offset_in_region == right->offset_in_region &&
        left->readonly == right->readonly && left->romd_mode == right->romd_mode &&
        left->nonvolatile == right->nonvolatile && left->unmergeable == right->unmergeable;
}

static void lqemu_view_notify(AddressSpace *space, const FlatView *before,
                               const FlatView *after, bool additions)
{
    const FlatView *scan = additions ? after : before;
    const FlatView *other = additions ? before : after;
    unsigned cursor = 0;
    /* Each pass scans one map, advancing the matching cursor monotonically.
     * All removals finish before the insertion/logging pass begins.
     */
    for (unsigned index = 0; index < scan->nr; index++) {
        FlatRange *range = &scan->ranges[index];
        while (cursor < other->nr &&
               int128_lt(other->ranges[cursor].addr.start, range->addr.start)) {
            cursor++;
        }
        FlatRange *match = cursor < other->nr ? &other->ranges[cursor] : NULL;
        bool same = match && lqemu_same_mapping(range, match);
        if (!additions) {
            if (!same) {
                lqemu_coalesced_all(range, space, false);
                MEMORY_LISTENER_UPDATE_REGION(range, space, Reverse, region_del);
            }
        } else if (!same) {
            MEMORY_LISTENER_UPDATE_REGION(range, space, Forward, region_add);
            lqemu_coalesced_all(range, space, true);
        } else {
            MEMORY_LISTENER_UPDATE_REGION(range, space, Forward, region_nop);
            uint8_t old_mask = match->dirty_log_mask;
            uint8_t new_mask = range->dirty_log_mask;
            if (new_mask & ~old_mask) {
                MEMORY_LISTENER_UPDATE_REGION(range, space, Forward, log_start, old_mask, new_mask);
            }
            if (old_mask & ~new_mask) {
                MEMORY_LISTENER_UPDATE_REGION(range, space, Reverse, log_stop, old_mask, new_mask);
            }
        }
    }
}

void memory_region_transaction_begin(void)
{
    qemu_flush_coalesced_mmio_buffer();
    assert(lqemu_update_depth != UINT_MAX);
    lqemu_update_depth++;
}

void memory_region_transaction_commit(void)
{
    assert(bql_locked() && lqemu_update_depth);
    if (--lqemu_update_depth) { return; }
    AddressSpace *space;
    if (memory_region_update_pending) {
        lqemu_view_cache_rebuild();
        MEMORY_LISTENER_CALL_GLOBAL(begin, Forward);
        QTAILQ_FOREACH(space, &address_spaces, address_spaces_link) {
            lqemu_view_publish(space);
            lqemu_events_refresh(space);
        }
        memory_region_update_pending = false;
        ioeventfd_update_pending = false;
        MEMORY_LISTENER_CALL_GLOBAL(commit, Forward);
    } else if (ioeventfd_update_pending) {
        QTAILQ_FOREACH(space, &address_spaces, address_spaces_link) {
            lqemu_events_refresh(space);
        }
        ioeventfd_update_pending = false;
    }
}
