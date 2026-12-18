/* Region ownership, teardown, metadata and topology-affecting attributes.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
static void memory_region_finalize(Object *object)
{
    MemoryRegion *region = MEMORY_REGION(object);
    assert(!region->container);
    /* Finalization is already unreachable from live maps. Avoid re-enabling
     * topology publication while removing the remaining child ownerships. */
    region->enabled = false;
    memory_region_transaction_begin();
    MemoryRegion *child;
    while ((child = QTAILQ_FIRST(&region->subregions))) { memory_region_del_subregion(region, child); }
    memory_region_transaction_commit();
    region->destructor(region);
    memory_region_clear_coalescing(region);
    g_free(region->ioeventfds);
    g_free((char *)region->name);
}

Object *memory_region_owner(MemoryRegion *region) { return OBJECT(region)->parent; }

uint64_t memory_region_get_alignment(const MemoryRegion *region)
{ return region->align; }

bool memory_region_is_mapped(MemoryRegion *region)
{ return region->container != NULL || region->mapped_via_alias != 0; }

void memory_region_ref(MemoryRegion *region)
{
    /* Keep callback state alive together with its owner. Ownerless regions
     * retain the existing permanent-lifetime contract. */
    if (region && region->owner) { object_ref(region->owner); }
}
void memory_region_unref(MemoryRegion *region)
{
    if (region && region->owner) { object_unref(region->owner); }
}
uint64_t memory_region_size(MemoryRegion *region)
{ return int128_eq(region->size, int128_2_64()) ? UINT64_MAX : int128_get64(region->size); }
const char *memory_region_name(const MemoryRegion *region)
{
    if (!region->name) {
        ((MemoryRegion *)region)->name = g_strdup(object_get_canonical_path_component(OBJECT(region)));
    }
    return region->name;
}
bool memory_region_is_ram_device(MemoryRegion *region) { return region->ram_device; }
bool memory_region_is_protected(MemoryRegion *region)
{ return region->ram && (region->ram_block->flags & RAM_PROTECTED); }
bool memory_region_has_guest_memfd(MemoryRegion *region)
{ return region->ram_block && region->ram_block->guest_memfd >= 0; }

static void lqemu_region_flag(MemoryRegion *region, bool *flag, bool value)
{
    if (*flag == value) { return; }
    memory_region_transaction_begin();
    *flag = value;
    memory_region_update_pending |= region->enabled;
    memory_region_transaction_commit();
}
void memory_region_set_readonly(MemoryRegion *region, bool value)
{ lqemu_region_flag(region, &region->readonly, value); }
void memory_region_set_nonvolatile(MemoryRegion *region, bool value)
{ lqemu_region_flag(region, &region->nonvolatile, value); }
void memory_region_rom_device_set_romd(MemoryRegion *region, bool value)
{ lqemu_region_flag(region, &region->romd_mode, value); }
