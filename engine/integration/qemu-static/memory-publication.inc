/* Physical view generation, cache ownership and RCU publication.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
static GHashTable *lqemu_view_cache;
/* A permanent reference keeps the shared empty view out of RCU retirement. */
static FlatView *lqemu_empty_view;

static MemoryRegion *lqemu_view_key(MemoryRegion *node)
{
    while (node && node->enabled) {
        if (node->alias) {
            if (node->alias_offset || int128_lt(node->size, node->alias->size)) {
                return node;
            }
            node = node->alias;
        } else if (node->terminates) {
            return node;
        } else {
            MemoryRegion *child, *only = NULL;
            unsigned enabled = 0;
            QTAILQ_FOREACH(child, &node->subregions, subregions_link) {
                if (child->enabled) {
                    only = child;
                    if (++enabled == 2) { break; }
                }
            }
            if (!enabled) { return NULL; }
            if (enabled != 1 || only->addr || int128_lt(node->size, only->size)) {
                return node;
            }
            node = only;
        }
    }
    return NULL;
}

static FlatView *lqemu_view_build(MemoryRegion *root)
{
    FlatView *view = lqemu_view_create(root);
    if (root) {
        lqemu_render_memory_region(view, root, int128_zero(),
            addrrange_make(int128_zero(), int128_2_64()), false, false, false);
    }
    lqemu_view_compact(view);
    view->dispatch = address_space_dispatch_new(view);
    for (unsigned index = 0; index < view->nr; index++) {
        MemoryRegionSection section = section_from_flat_range(&view->ranges[index], view);
        flatview_add_to_dispatch(view, &section);
    }
    address_space_dispatch_compact(view->dispatch);
    return view;
}

static void lqemu_view_cache_init(void)
{
    if (lqemu_view_cache) { return; }
    if (!lqemu_empty_view) { lqemu_empty_view = lqemu_view_build(NULL); }
    lqemu_view_cache = g_hash_table_new_full(g_direct_hash, g_direct_equal,
        NULL, (GDestroyNotify)flatview_unref);
    bool acquired = lqemu_view_acquire(lqemu_empty_view);
    assert(acquired);
    g_hash_table_insert(lqemu_view_cache, NULL, lqemu_empty_view);
}

static FlatView *lqemu_view_cached(MemoryRegion *root)
{
    lqemu_view_cache_init();
    MemoryRegion *key = lqemu_view_key(root);
    FlatView *view = g_hash_table_lookup(lqemu_view_cache, key);
    if (!view) {
        view = lqemu_view_build(key);
        g_hash_table_insert(lqemu_view_cache, key, view);
    }
    return view;
}

static void lqemu_view_cache_rebuild(void)
{
    GHashTable *previous = lqemu_view_cache;
    lqemu_view_cache = NULL;
    lqemu_view_cache_init();
    AddressSpace *space;
    QTAILQ_FOREACH(space, &address_spaces, address_spaces_link) {
        lqemu_view_cached(space->root);
    }
    /* Current address-space maps keep their ownership until publication. */
    if (previous) { g_hash_table_unref(previous); }
}

static void lqemu_view_publish(AddressSpace *space)
{
    FlatView *next = lqemu_view_cached(space->root);
    FlatView *previous = address_space_to_flatview(space);
    if (previous == next) { return; }
    bool acquired = lqemu_view_acquire(next);
    assert(acquired);
    if (previous) {
        acquired = lqemu_view_acquire(previous);
        assert(acquired);
    }
    if (!QTAILQ_EMPTY(&space->listeners)) {
        FlatView empty = { .nr = 0 };
        FlatView *before = previous ? previous : &empty;
        lqemu_view_notify(space, before, next, false);
        lqemu_view_notify(space, before, next, true);
    }
    qatomic_rcu_set(&space->current_map, next);
    if (previous) {
        flatview_unref(previous); /* Previous map's ownership. */
        flatview_unref(previous); /* Guard covering listener notifications. */
    }
}
