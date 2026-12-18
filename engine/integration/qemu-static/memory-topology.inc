/* Independent cold-path construction of the MCU physical region view.
 * Region traversal produces priority-ordered candidates. A boundary sweep
 * then chooses the first candidate covering each interval. No guest access,
 * device callback, virtual clock or host time is involved.
 * SPDX-License-Identifier: GPL-3.0-or-later */
typedef struct LqTopologyTask {
    MemoryRegion *region;
    Int128 parent, begin, end;
    bool readonly, nonvolatile, unmergeable;
    enum { LQ_TOPO_VISIT, LQ_TOPO_EMIT, LQ_TOPO_EXIT } action;
} LqTopologyTask;

typedef struct LqTopologyCandidate {
    MemoryRegion *region;
    Int128 origin, begin, end;
    bool readonly, nonvolatile, unmergeable;
} LqTopologyCandidate;

static gint lq_topology_compare_points(gconstpointer left, gconstpointer right)
{
    Int128 a = *(const Int128 *)left, b = *(const Int128 *)right;
    return int128_lt(a, b) ? -1 : int128_gt(a, b) ? 1 : 0;
}

static void lqemu_render_memory_region(FlatView *view, MemoryRegion *root,
                                       Int128 parent, LqemuMemorySpan clip,
                                       bool readonly, bool nonvolatile,
                                       bool unmergeable)
{
    /* This replaces the complete top-level render, not a recursive insertion
     * into an existing view. The caller owns an empty, unpublished view. */
    assert(view->nr == 0);
    g_autoptr(GArray) work = g_array_new(false, false, sizeof(LqTopologyTask));
    g_autoptr(GArray) candidates = g_array_new(false, false, sizeof(LqTopologyCandidate));
    g_autoptr(GArray) points = g_array_new(false, false, sizeof(Int128));
    g_autoptr(GHashTable) ancestors = g_hash_table_new(g_direct_hash, g_direct_equal);
    LqTopologyTask first = { .region = root, .parent = parent, .begin = clip.start,
        .end = int128_add(clip.start, clip.size), .readonly = readonly,
        .nonvolatile = nonvolatile, .unmergeable = unmergeable, .action = LQ_TOPO_VISIT };
    g_array_append_val(work, first);
    while (work->len) {
        LqTopologyTask task = g_array_index(work, LqTopologyTask, work->len - 1);
        g_array_set_size(work, work->len - 1);
        MemoryRegion *node = task.region;
        if (task.action == LQ_TOPO_EXIT) {
            bool removed = g_hash_table_remove(ancestors, node);
            assert(removed);
            continue;
        }
        if (task.action == LQ_TOPO_EMIT) {
            LqTopologyCandidate candidate = { .region = node, .origin = task.parent,
                .begin = task.begin, .end = task.end, .readonly = task.readonly,
                .nonvolatile = task.nonvolatile, .unmergeable = task.unmergeable };
            g_array_append_val(candidates, candidate);
            g_array_append_val(points, task.begin);
            g_array_append_val(points, task.end);
            continue;
        }
        if (!node->enabled) { continue; }
        Int128 origin = int128_add(task.parent, int128_make64(node->addr));
        Int128 begin = int128_max(task.begin, origin);
        Int128 end = int128_min(task.end, int128_add(origin, node->size));
        if (!int128_lt(begin, end)) { continue; }
        if (g_hash_table_contains(ancestors, node)) {
            error_report("LQEMU: cyclic physical memory region graph");
            abort();
        }
        g_hash_table_add(ancestors, node);
        LqTopologyTask next = { .region = node, .parent = origin, .begin = begin, .end = end,
            .readonly = task.readonly || node->readonly,
            .nonvolatile = task.nonvolatile || node->nonvolatile,
            .unmergeable = task.unmergeable || node->unmergeable, .action = LQ_TOPO_EXIT };
        g_array_append_val(work, next);
        if (node->alias) {
            next.region = node->alias;
            next.parent = int128_sub(int128_sub(origin, int128_make64(node->alias_offset)),
                                     int128_make64(node->alias->addr));
            next.action = LQ_TOPO_VISIT;
            g_array_append_val(work, next);
            continue;
        }
        if (node->terminates) {
            next.action = LQ_TOPO_EMIT;
            g_array_append_val(work, next);
        }
        /* The stored child order is already priority order. Reverse pushing
         * preserves it on the explicit stack; parent fallback is emitted last. */
        MemoryRegion *child;
        QTAILQ_FOREACH_REVERSE(child, &node->subregions, subregions_link) {
            next.region = child;
            next.action = LQ_TOPO_VISIT;
            g_array_append_val(work, next);
        }
    }
    assert(g_hash_table_size(ancestors) == 0);
    g_array_sort(points, lq_topology_compare_points);
    unsigned previous_winner = UINT_MAX;
    for (unsigned edge = 1; edge < points->len; edge++) {
        Int128 begin = g_array_index(points, Int128, edge - 1);
        Int128 end = g_array_index(points, Int128, edge);
        if (int128_eq(begin, end)) { continue; }
        unsigned winner = UINT_MAX;
        for (unsigned index = 0; index < candidates->len; index++) {
            LqTopologyCandidate *candidate = &g_array_index(candidates, LqTopologyCandidate, index);
            if (int128_le(candidate->begin, begin) && int128_le(end, candidate->end)) {
                winner = index;
                break;
            }
        }
        if (winner == UINT_MAX) { previous_winner = UINT_MAX; continue; }
        /* Lower-priority boundaries must not split an unmergeable winning
         * candidate. Distinct candidates retain their own boundaries. */
        if (winner == previous_winner && view->nr &&
            int128_eq(lqemu_span_end(view->ranges[view->nr - 1].addr), begin)) {
            int128_addto(&view->ranges[view->nr - 1].addr.size, int128_sub(end, begin));
            continue;
        }
        LqTopologyCandidate *candidate = &g_array_index(candidates, LqTopologyCandidate, winner);
        FlatRange range = { .mr = candidate->region,
            .offset_in_region = int128_get64(int128_sub(begin, candidate->origin)),
            .addr = { .start = begin, .size = int128_sub(end, begin) },
            .dirty_log_mask = memory_region_get_dirty_log_mask(candidate->region),
            .romd_mode = candidate->region->romd_mode, .readonly = candidate->readonly,
            .nonvolatile = candidate->nonvolatile, .unmergeable = candidate->unmergeable };
        lqemu_view_append(view, &range);
        previous_winner = winner;
    }
}
