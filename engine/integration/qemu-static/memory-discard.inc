/* RAM-region discard-manager bridge for the LQEMU MCU profile.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Population state and listener coordination belong to each manager backend.
 */
RamDiscardManager *memory_region_get_ram_discard_manager(MemoryRegion *region)
{
    return memory_region_is_ram(region) ? region->rdm : NULL;
}

void memory_region_set_ram_discard_manager(MemoryRegion *region,
                                           RamDiscardManager *manager)
{
    g_assert(memory_region_is_ram(region));
    g_assert(manager == NULL || region->rdm == NULL);
    region->rdm = manager;
}

static RamDiscardManagerClass *lqemu_discard_methods(const RamDiscardManager *manager)
{
    return RAM_DISCARD_MANAGER_GET_CLASS(manager);
}

uint64_t ram_discard_manager_get_min_granularity(const RamDiscardManager *manager,
                                                 const MemoryRegion *region)
{
    RamDiscardManagerClass *methods = lqemu_discard_methods(manager);
    g_assert(methods->get_min_granularity != NULL);
    return methods->get_min_granularity(manager, region);
}

bool ram_discard_manager_is_populated(const RamDiscardManager *manager,
                                      const MemoryRegionSection *range)
{
    RamDiscardManagerClass *methods = lqemu_discard_methods(manager);
    g_assert(methods->is_populated != NULL);
    return methods->is_populated(manager, range);
}

int ram_discard_manager_replay_populated(const RamDiscardManager *manager,
                                         MemoryRegionSection *range,
                                         ReplayRamPopulate callback, void *context)
{
    RamDiscardManagerClass *methods = lqemu_discard_methods(manager);
    g_assert(methods->replay_populated != NULL);
    return methods->replay_populated(manager, range, callback, context);
}

void ram_discard_manager_replay_discarded(const RamDiscardManager *manager,
                                          MemoryRegionSection *range,
                                          ReplayRamDiscard callback, void *context)
{
    RamDiscardManagerClass *methods = lqemu_discard_methods(manager);
    g_assert(methods->replay_discarded != NULL);
    methods->replay_discarded(manager, range, callback, context);
}

void ram_discard_manager_register_listener(RamDiscardManager *manager,
                                           RamDiscardListener *observer,
                                           MemoryRegionSection *range)
{
    RamDiscardManagerClass *methods = lqemu_discard_methods(manager);
    g_assert(methods->register_listener != NULL);
    methods->register_listener(manager, observer, range);
}

void ram_discard_manager_unregister_listener(RamDiscardManager *manager,
                                             RamDiscardListener *observer)
{
    RamDiscardManagerClass *methods = lqemu_discard_methods(manager);
    g_assert(methods->unregister_listener != NULL);
    methods->unregister_listener(manager, observer);
}
