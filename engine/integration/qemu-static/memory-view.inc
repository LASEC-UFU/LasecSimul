/* Independent ownership and storage of immutable physical memory views.
 * Published views are retained atomically and retired only after RCU readers.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static FlatView *lqemu_view_create(MemoryRegion *root)
{
    FlatView *result = g_new0(FlatView, 1);
    result->root = root;
    result->ref = 1;
    memory_region_ref(root);
    trace_flatview_new(result, root);
    return result;
}

static void lqemu_view_append(FlatView *view, const FlatRange *range)
{
    assert(view->nr < UINT_MAX);
    if (view->nr == view->nr_allocated) {
        uint64_t capacity = (uint64_t)view->nr_allocated + view->nr_allocated / 2 + 8;
        view->nr_allocated = MIN(capacity, UINT_MAX);
        view->ranges = g_realloc_n(view->ranges, view->nr_allocated, sizeof(*view->ranges));
    }
    memory_region_ref(range->mr);
    view->ranges[view->nr++] = *range;
}

static bool lqemu_view_acquire(FlatView *view)
{
    unsigned observed = qatomic_read(&view->ref);
    while (observed != 0) {
        assert(observed != UINT_MAX);
        unsigned previous = qatomic_cmpxchg(&view->ref, observed, observed + 1);
        if (previous == observed) { return true; }
        observed = previous;
    }
    /* The caller locating a view under RCU must retry the current map. */
    return false;
}

static void lqemu_view_retire(FlatView *view)
{
    MemoryRegion *root = view->root;
    trace_flatview_destroy(view, root);
    if (view->dispatch) { address_space_dispatch_free(view->dispatch); }
    for (unsigned range = 0; range < view->nr; range++) {
        memory_region_unref(view->ranges[range].mr);
    }
    g_free(view->ranges);
    memory_region_unref(root);
    g_free(view);
}

void flatview_unref(FlatView *view)
{
    unsigned observed = qatomic_read(&view->ref);
    for (;;) {
        assert(observed > 0);
        unsigned previous = qatomic_cmpxchg(&view->ref, observed, observed - 1);
        if (previous == observed) { break; }
        observed = previous;
    }
    if (observed == 1) {
        assert(view->root);
        trace_flatview_destroy_rcu(view, view->root);
        call_rcu(view, lqemu_view_retire, rcu);
    }
}

static bool lqemu_view_joinable(const FlatRange *left, const FlatRange *right)
{
    if (left->mr != right->mr || left->unmergeable || right->unmergeable) { return false; }
    if (left->readonly != right->readonly || left->nonvolatile != right->nonvolatile ||
        left->romd_mode != right->romd_mode || left->dirty_log_mask != right->dirty_log_mask) { return false; }
    Int128 physical_end = int128_add(left->addr.start, left->addr.size);
    Int128 region_end = int128_add(int128_make64(left->offset_in_region), left->addr.size);
    return int128_eq(physical_end, right->addr.start) &&
           int128_eq(region_end, int128_make64(right->offset_in_region));
}

static void lqemu_view_compact(FlatView *view)
{
    unsigned output = 0;
    for (unsigned input = 0; input < view->nr; input++) {
        FlatRange current = view->ranges[input];
        if (output && lqemu_view_joinable(&view->ranges[output - 1], &current)) {
            int128_addto(&view->ranges[output - 1].addr.size, current.addr.size);
            memory_region_unref(current.mr);
        } else {
            view->ranges[output++] = current;
        }
    }
    view->nr = output;
}
