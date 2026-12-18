/* Ordered physical-view interval lookup.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
static FlatRange *lqemu_view_lookup(FlatView *view, LqemuMemorySpan query)
{
    unsigned low = 0, high = view->nr;

    /* Range ends are strictly increasing in a canonical, disjoint view.
     * Find the first end beyond the query origin, then test its start.
     * Int128 keeps an endpoint at 2^64 representable without wraparound.
     * A zero-length query retains the legacy interior-point semantics.
     */
    while (low < high) {
        unsigned middle = low + (high - low) / 2;
        FlatRange *range = &view->ranges[middle];
        if (int128_le(lqemu_span_end(range->addr), query.start)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    if (low == view->nr ||
        int128_ge(view->ranges[low].addr.start, lqemu_span_end(query))) {
        return NULL;
    }
    return &view->ranges[low];
}
