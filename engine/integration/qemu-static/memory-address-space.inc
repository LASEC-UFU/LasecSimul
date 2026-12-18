/* Address-space membership and deferred teardown of retained views.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
void address_space_init(AddressSpace *space, MemoryRegion *root, const char *name)
{
    memory_region_ref(root);
    space->root = root;
    space->current_map = NULL;
    space->ioeventfds = NULL;
    space->ioeventfd_nb = 0;
    space->ioeventfd_notifiers = 0;
    QTAILQ_INIT(&space->listeners);
    QLIST_INIT(&space->map_client_list);
    qemu_mutex_init(&space->map_client_list_lock);
    space->max_bounce_buffer_size = DEFAULT_MAX_BOUNCE_BUFFER_SIZE;
    space->bounce_buffer_size = 0;
    space->name = g_strdup(name ? name : "anonymous");
    QTAILQ_INSERT_TAIL(&address_spaces, space, address_spaces_link);
    lqemu_view_publish(space);
    lqemu_events_refresh(space);
}

static void lqemu_space_retire(AddressSpace *space)
{
    assert(qatomic_read(&space->bounce_buffer_size) == 0);
    assert(QLIST_EMPTY(&space->map_client_list) && QTAILQ_EMPTY(&space->listeners));
    qemu_mutex_destroy(&space->map_client_list_lock);
    flatview_unref(space->current_map);
    g_free(space->ioeventfds);
    g_free(space->name);
    /* The space itself may be embedded in the root's owner. Release last. */
    memory_region_unref(space->root);
}

static void lqemu_space_release_cache(MemoryRegion *key)
{
    if (!key || !lqemu_view_cache) { return; }
    AddressSpace *remaining;
    QTAILQ_FOREACH(remaining, &address_spaces, address_spaces_link) {
        if (lqemu_view_key(remaining->root) == key) { return; }
    }
    /* Cache membership is not an independent reason to retain an unused root.
     * Published maps and explicit view handles keep their own references. */
    g_hash_table_remove(lqemu_view_cache, key);
}

void address_space_destroy(AddressSpace *space)
{
    MemoryRegion *root = space->root;
    MemoryRegion *key = address_space_to_flatview(space)->root;
    memory_region_transaction_begin();
    space->root = NULL;
    memory_region_transaction_commit();
    QTAILQ_REMOVE(&address_spaces, space, address_spaces_link);
    space->root = root;
    lqemu_space_release_cache(key);
    call_rcu(space, lqemu_space_retire, rcu);
}
