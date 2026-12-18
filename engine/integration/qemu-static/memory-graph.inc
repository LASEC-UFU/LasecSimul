/* Mutable region hierarchy feeding the immutable physical-view builder.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
static void lqemu_graph_insert(MemoryRegion *parent, MemoryRegion *region)
{
    /* Higher priorities precede lower ones; newest equal priority wins. */
    MemoryRegion *previous = QTAILQ_LAST(&parent->subregions);
    while (previous && previous->priority <= region->priority) {
        previous = QTAILQ_PREV(previous, subregions_link);
    }
    if (previous) { QTAILQ_INSERT_AFTER(&parent->subregions, previous, region, subregions_link); }
    else { QTAILQ_INSERT_HEAD(&parent->subregions, region, subregions_link); }
}

static void lqemu_graph_attach(MemoryRegion *parent, hwaddr offset, MemoryRegion *region, int priority)
{
    assert(!region->container);
    memory_region_transaction_begin();
    memory_region_ref(region);
    region->priority = priority;
    region->addr = offset;
    region->container = parent;
    for (MemoryRegion *target = region->alias; target; target = target->alias) {
        assert(target->mapped_via_alias < INT_MAX);
        target->mapped_via_alias++;
    }
    lqemu_graph_insert(parent, region);
    memory_region_update_pending |= parent->enabled && region->enabled;
    memory_region_transaction_commit();
}

void memory_region_add_subregion(MemoryRegion *parent, hwaddr offset, MemoryRegion *region)
{ lqemu_graph_attach(parent, offset, region, 0); }

void memory_region_add_subregion_overlap(MemoryRegion *parent, hwaddr offset,
                                         MemoryRegion *region, int priority)
{ lqemu_graph_attach(parent, offset, region, priority); }

void memory_region_del_subregion(MemoryRegion *parent, MemoryRegion *region)
{
    assert(region->container == parent);
    memory_region_transaction_begin();
    memory_region_update_pending |= parent->enabled && region->enabled;
    QTAILQ_REMOVE(&parent->subregions, region, subregions_link);
    region->container = NULL;
    for (MemoryRegion *target = region->alias; target; target = target->alias) {
        assert(target->mapped_via_alias > 0);
        target->mapped_via_alias--;
    }
    memory_region_unref(region);
    memory_region_transaction_commit();
}

void memory_region_set_enabled(MemoryRegion *region, bool enabled)
{
    if (region->enabled == enabled) { return; }
    memory_region_transaction_begin();
    region->enabled = enabled;
    memory_region_update_pending = true;
    memory_region_transaction_commit();
}

void memory_region_set_size(MemoryRegion *region, uint64_t size)
{
    Int128 extent = size == UINT64_MAX ? int128_2_64() : int128_make64(size);
    if (int128_eq(region->size, extent)) { return; }
    memory_region_transaction_begin();
    region->size = extent;
    memory_region_update_pending = true;
    memory_region_transaction_commit();
}

void memory_region_set_address(MemoryRegion *region, hwaddr address)
{
    if (region->addr == address) { return; }
    MemoryRegion *parent = region->container;
    if (!parent) { region->addr = address; return; }
    memory_region_transaction_begin();
    region->addr = address;
    /* Ownership and alias mapping counts survive a move within one parent. */
    QTAILQ_REMOVE(&parent->subregions, region, subregions_link);
    lqemu_graph_insert(parent, region);
    memory_region_update_pending |= parent->enabled && region->enabled;
    memory_region_transaction_commit();
}

void memory_region_set_alias_offset(MemoryRegion *region, hwaddr offset)
{
    assert(region->alias);
    if (region->alias_offset == offset) { return; }
    memory_region_transaction_begin();
    region->alias_offset = offset;
    memory_region_update_pending |= region->enabled;
    memory_region_transaction_commit();
}

void memory_region_set_unmergeable(MemoryRegion *region, bool unmergeable)
{
    if (region->unmergeable == unmergeable) { return; }
    memory_region_transaction_begin();
    region->unmergeable = unmergeable;
    memory_region_update_pending |= region->enabled;
    memory_region_transaction_commit();
}
