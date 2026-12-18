/* Queries and retained handles into published physical memory views.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
FlatView *address_space_get_flatview(AddressSpace *space)
{
    RCU_READ_LOCK_GUARD();
    for (;;) {
        FlatView *candidate = address_space_to_flatview(space);
        if (lqemu_view_acquire(candidate)) { return candidate; }
        /* RCU protects the retired object while the current map is retried. */
    }
}

void flatview_for_each_range(FlatView *view, flatview_cb callback, void *opaque)
{
    assert(view && callback);
    for (unsigned index = 0; index < view->nr; index++) {
        FlatRange *range = &view->ranges[index];
        if (callback(range->addr.start, range->addr.size, range->mr,
                     range->offset_in_region, opaque)) { return; }
    }
}

/* Borrowed result: the caller holds RCU or otherwise owns the selected view. */
static MemoryRegionSection lqemu_region_query(MemoryRegion *origin, hwaddr offset, uint64_t size)
{
    MemoryRegionSection result = { 0 };
    MemoryRegion *root = origin;
    for (;;) {
        offset += root->addr;
        if (!root->container) { break; }
        root = root->container;
    }
    AddressSpace *space;
    QTAILQ_FOREACH(space, &address_spaces, address_spaces_link) {
        if (space->root == root) { break; }
    }
    if (!space) { return result; }
    FlatView *view = address_space_to_flatview(space);
    LqemuMemorySpan query = lqemu_span(int128_make64(offset), int128_make64(size));
    FlatRange *range = lqemu_view_lookup(view, query);
    if (!range) { return result; }
    Int128 begin = int128_max(query.start, range->addr.start);
    Int128 end = int128_min(lqemu_span_end(query), lqemu_span_end(range->addr));
    result.mr = range->mr;
    result.fv = view;
    result.offset_within_address_space = int128_get64(begin);
    result.offset_within_region = range->offset_in_region +
        int128_get64(int128_sub(begin, range->addr.start));
    result.size = int128_sub(end, begin);
    result.readonly = range->readonly;
    result.nonvolatile = range->nonvolatile;
    return result;
}

MemoryRegionSection memory_region_find(MemoryRegion *origin, hwaddr offset, uint64_t size)
{
    RCU_READ_LOCK_GUARD();
    MemoryRegionSection result = lqemu_region_query(origin, offset, size);
    if (result.mr) { memory_region_ref(result.mr); }
    return result;
}

MemoryRegionSection *memory_region_section_new_copy(MemoryRegionSection *source)
{
    MemoryRegionSection *copy = g_new(MemoryRegionSection, 1);
    *copy = *source;
    if (copy->fv) {
        bool acquired = lqemu_view_acquire(copy->fv);
        g_assert(acquired);
    }
    if (copy->mr) { memory_region_ref(copy->mr); }
    return copy;
}

void memory_region_section_free_copy(MemoryRegionSection *section)
{
    if (section->mr) { memory_region_unref(section->mr); }
    if (section->fv) { flatview_unref(section->fv); }
    g_free(section);
}

bool memory_region_present(MemoryRegion *container, hwaddr offset)
{
    RCU_READ_LOCK_GUARD();
    MemoryRegion *found = lqemu_region_query(container, offset, 1).mr;
    return found && found != container;
}
