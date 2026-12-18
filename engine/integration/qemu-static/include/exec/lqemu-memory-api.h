/* Out-of-line services shared with retained memory/device backends.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_MEMORY_API_H
#define LQEMU_MEMORY_API_H

/* Region construction, ownership and metadata. */
void memory_region_init(MemoryRegion *region, Object *owner, const char *name, uint64_t length);
void memory_region_init_io(MemoryRegion *region, Object *owner, const MemoryRegionOps *methods, void *context, const char *name, uint64_t length);
void memory_region_init_alias(MemoryRegion *region, Object *owner, const char *name, MemoryRegion *target, hwaddr offset, uint64_t length);
void memory_region_init_iommu(void *storage, size_t bytes, const char *type, Object *owner, const char *name, uint64_t length);
void memory_region_init_ram_ptr(MemoryRegion *region, Object *owner, const char *name, uint64_t length, void *host);
void memory_region_init_ram_device_ptr(MemoryRegion *region, Object *owner, const char *name, uint64_t length, void *host);
bool memory_region_init_ram_nomigrate(MemoryRegion *region, Object *owner, const char *name, uint64_t length, Error **error);
bool memory_region_init_ram_flags_nomigrate(MemoryRegion *region, Object *owner, const char *name, uint64_t length, uint32_t flags, Error **error);
bool memory_region_init_ram(MemoryRegion *region, Object *owner, const char *name, uint64_t length, Error **error);
bool memory_region_init_ram_guest_memfd(MemoryRegion *region, Object *owner, const char *name, uint64_t length, Error **error);
bool memory_region_init_rom(MemoryRegion *region, Object *owner, const char *name, uint64_t length, Error **error);
bool memory_region_init_rom_nomigrate(MemoryRegion *region, Object *owner, const char *name, uint64_t length, Error **error);
bool memory_region_init_rom_device(MemoryRegion *region, Object *owner, const MemoryRegionOps *methods, void *context, const char *name, uint64_t length, Error **error);
bool memory_region_init_rom_device_nomigrate(MemoryRegion *region, Object *owner, const MemoryRegionOps *methods, void *context, const char *name, uint64_t length, Error **error);
bool memory_region_init_resizeable_ram(MemoryRegion *region, Object *owner, const char *name, uint64_t length, uint64_t maximum, void (*resized)(const char *, uint64_t, void *), Error **error);
bool memory_region_init_ram_from_file(MemoryRegion *region, Object *owner, const char *name, uint64_t length, uint64_t alignment, uint32_t flags, const char *path, ram_addr_t offset, Error **error);
bool memory_region_init_ram_from_fd(MemoryRegion *region, Object *owner, const char *name, uint64_t length, uint32_t flags, int fd, ram_addr_t offset, Error **error);
void memory_region_ref(MemoryRegion *region);
void memory_region_unref(MemoryRegion *region);
Object *memory_region_owner(MemoryRegion *region);
const char *memory_region_name(const MemoryRegion *region);
uint64_t memory_region_size(MemoryRegion *region);
uint64_t memory_region_get_alignment(const MemoryRegion *region);
bool memory_region_is_ram_device(MemoryRegion *region);
bool memory_region_is_protected(MemoryRegion *region);
bool memory_region_has_guest_memfd(MemoryRegion *region);
bool memory_region_is_mapped(MemoryRegion *region);
bool memory_region_present(MemoryRegion *region, hwaddr offset);
int memory_region_get_fd(MemoryRegion *region);
void *memory_region_get_ram_ptr(MemoryRegion *region);
ram_addr_t memory_region_get_ram_addr(MemoryRegion *region);
MemoryRegion *memory_region_from_host(void *host, ram_addr_t *offset);
void memory_region_ram_resize(MemoryRegion *region, ram_addr_t length, Error **error);
void memory_region_msync(MemoryRegion *region, hwaddr offset, hwaddr length);
void memory_region_writeback(MemoryRegion *region, hwaddr offset, hwaddr length);

/* Map mutation and stable-view interfaces. */
void memory_region_transaction_begin(void);
void memory_region_transaction_commit(void);
void memory_region_add_subregion(MemoryRegion *parent, hwaddr offset, MemoryRegion *child);
void memory_region_add_subregion_overlap(MemoryRegion *parent, hwaddr offset, MemoryRegion *child, int priority);
void memory_region_del_subregion(MemoryRegion *parent, MemoryRegion *child);
void memory_region_set_readonly(MemoryRegion *region, bool value);
void memory_region_set_nonvolatile(MemoryRegion *region, bool value);
void memory_region_rom_device_set_romd(MemoryRegion *region, bool value);
void memory_region_set_enabled(MemoryRegion *region, bool value);
void memory_region_set_unmergeable(MemoryRegion *region, bool value);
void memory_region_set_address(MemoryRegion *region, hwaddr offset);
void memory_region_set_alias_offset(MemoryRegion *region, hwaddr offset);
void memory_region_set_size(MemoryRegion *region, uint64_t length);
MemoryRegionSection memory_region_find(MemoryRegion *region, hwaddr offset, uint64_t length);
MemoryRegionSection *memory_region_section_new_copy(MemoryRegionSection *range);
void memory_region_section_free_copy(MemoryRegionSection *range);
MemoryRegionSection *memory_region_subpage_section(MemoryRegionSection *range, hwaddr *offset, unsigned width);
MemoryRegionSection *memory_region_subpage_part(MemoryRegionSection *range, hwaddr *offset, unsigned width, hwaddr *first, hwaddr *end);
void flatview_for_each_range(FlatView *view, flatview_cb callback, void *context);
void memory_listener_register(MemoryListener *observer, AddressSpace *space);
void memory_listener_unregister(MemoryListener *observer);
void address_space_remove_listeners(AddressSpace *space);
void address_space_init(AddressSpace *space, MemoryRegion *root, const char *name);
void address_space_destroy(AddressSpace *space);

/* Dirty tracking, coalescing and event registration. */
uint8_t memory_region_get_dirty_log_mask(MemoryRegion *region);
bool memory_region_is_logging(MemoryRegion *region, uint8_t client);
void memory_region_set_log(MemoryRegion *region, bool enable, unsigned client);
void memory_region_set_dirty(MemoryRegion *region, hwaddr offset, hwaddr length);
void memory_region_reset_dirty(MemoryRegion *region, hwaddr offset, hwaddr length, unsigned client);
void memory_region_clear_dirty_bitmap(MemoryRegion *region, hwaddr offset, hwaddr length);
DirtyBitmapSnapshot *memory_region_snapshot_and_clear_dirty(MemoryRegion *region, hwaddr offset, hwaddr length, unsigned client);
bool memory_region_snapshot_get_dirty(MemoryRegion *region, DirtyBitmapSnapshot *image, hwaddr offset, hwaddr length);
void memory_region_flush_rom_device(MemoryRegion *region, hwaddr offset, hwaddr length);
bool memory_global_dirty_log_start(unsigned reasons, Error **error);
void memory_global_dirty_log_stop(unsigned reasons);
void memory_global_dirty_log_sync(bool final);
void memory_global_after_dirty_log_sync(void);
void memory_region_add_coalescing(MemoryRegion *region, hwaddr offset, uint64_t length);
void memory_region_set_coalescing(MemoryRegion *region);
void memory_region_clear_coalescing(MemoryRegion *region);
void memory_region_set_flush_coalesced(MemoryRegion *region);
void memory_region_clear_flush_coalesced(MemoryRegion *region);
void memory_region_add_eventfd(MemoryRegion *region, hwaddr offset, unsigned width, bool match, uint64_t value, EventNotifier *event);
void memory_region_del_eventfd(MemoryRegion *region, hwaddr offset, unsigned width, bool match, uint64_t value, EventNotifier *event);

/* IOMMU and discard-manager services. */
uint64_t memory_region_iommu_get_min_page_size(IOMMUMemoryRegion *region);
int memory_region_iommu_num_indexes(IOMMUMemoryRegion *region);
int memory_region_iommu_attrs_to_index(IOMMUMemoryRegion *region, MemTxAttrs attrs);
int memory_region_iommu_get_attr(IOMMUMemoryRegion *region, enum IOMMUMemoryRegionAttr attribute, void *value);
int memory_region_register_iommu_notifier(MemoryRegion *region, IOMMUNotifier *observer, Error **error);
void memory_region_unregister_iommu_notifier(MemoryRegion *region, IOMMUNotifier *observer);
void memory_region_iommu_replay(IOMMUMemoryRegion *region, IOMMUNotifier *observer);
void memory_region_notify_iommu(IOMMUMemoryRegion *region, int index, const IOMMUTLBEvent event);
void memory_region_notify_iommu_one(IOMMUNotifier *observer, const IOMMUTLBEvent *event);
void memory_region_unmap_iommu_notifier_range(IOMMUNotifier *observer);
bool memory_get_xlat_addr(IOMMUTLBEntry *entry, void **host, ram_addr_t *physical, bool *read_only, bool *has_discard, Error **error);
RamDiscardManager *memory_region_get_ram_discard_manager(MemoryRegion *region);
void memory_region_set_ram_discard_manager(MemoryRegion *region, RamDiscardManager *manager);
uint64_t ram_discard_manager_get_min_granularity(const RamDiscardManager *manager, const MemoryRegion *region);
bool ram_discard_manager_is_populated(const RamDiscardManager *manager, const MemoryRegionSection *range);
int ram_discard_manager_replay_populated(const RamDiscardManager *manager, MemoryRegionSection *range, ReplayRamPopulate callback, void *context);
void ram_discard_manager_replay_discarded(const RamDiscardManager *manager, MemoryRegionSection *range, ReplayRamDiscard callback, void *context);
void ram_discard_manager_register_listener(RamDiscardManager *manager, RamDiscardListener *observer, MemoryRegionSection *range);
void ram_discard_manager_unregister_listener(RamDiscardManager *manager, RamDiscardListener *observer);
int ram_block_discard_disable(bool enable);
int ram_block_uncoordinated_discard_disable(bool enable);
int ram_block_discard_require(bool enable);
int ram_block_coordinated_discard_require(bool enable);
bool ram_block_discard_is_disabled(void);
bool ram_block_discard_is_required(void);

/* Dispatch and physical backing entry points. */
bool memory_region_access_valid(MemoryRegion *region, hwaddr offset, unsigned width, bool write, MemTxAttrs attrs);
void memory_region_accesses_abandoned(void);
MemTxResult memory_region_dispatch_read(MemoryRegion *region, hwaddr offset, uint64_t *value, MemOp operation, MemTxAttrs attrs);
MemTxResult memory_region_dispatch_write(MemoryRegion *region, hwaddr offset, uint64_t value, MemOp operation, MemTxAttrs attrs);
int memory_access_size(MemoryRegion *region, unsigned available, hwaddr offset);
bool prepare_mmio_access(MemoryRegion *region);
MemTxResult address_space_rw(AddressSpace *space, hwaddr offset, MemTxAttrs attrs, void *bytes, hwaddr length, bool write);
MemTxResult address_space_write(AddressSpace *space, hwaddr offset, MemTxAttrs attrs, const void *bytes, hwaddr length);
MemTxResult address_space_write_rom(AddressSpace *space, hwaddr offset, MemTxAttrs attrs, const void *bytes, hwaddr length);
MemTxResult address_space_read_full(AddressSpace *space, hwaddr offset, MemTxAttrs attrs, void *bytes, hwaddr length);
MemTxResult address_space_set(AddressSpace *space, hwaddr offset, uint8_t value, hwaddr length, MemTxAttrs attrs);
MemTxResult flatview_read_continue(FlatView *view, hwaddr offset, MemTxAttrs attrs, void *bytes, hwaddr length, hwaddr relative, hwaddr extent, MemoryRegion *region);
MemoryRegion *flatview_translate(FlatView *view, hwaddr offset, hwaddr *relative, hwaddr *extent, bool write, MemTxAttrs attrs);
IOMMUTLBEntry address_space_get_iotlb_entry(AddressSpace *space, hwaddr offset, bool write, MemTxAttrs attrs);
bool address_space_access_valid(AddressSpace *space, hwaddr offset, hwaddr length, bool write, MemTxAttrs attrs);
void *address_space_map(AddressSpace *space, hwaddr offset, hwaddr *length, bool write, MemTxAttrs attrs);
void address_space_unmap(AddressSpace *space, void *host, hwaddr length, bool write, hwaddr used);
void address_space_register_map_client(AddressSpace *space, QEMUBH *callback);
void address_space_unregister_map_client(AddressSpace *space, QEMUBH *callback);
void *qemu_map_ram_ptr(RAMBlock *allocation, ram_addr_t offset);
int64_t address_space_cache_init(MemoryRegionCache *cache, AddressSpace *space, hwaddr offset, hwaddr length, bool write);
void address_space_cache_invalidate(MemoryRegionCache *cache, hwaddr offset, hwaddr length);
void address_space_cache_destroy(MemoryRegionCache *cache);
MemTxResult address_space_read_cached_slow(MemoryRegionCache *cache, hwaddr offset, void *bytes, hwaddr length);
MemTxResult address_space_write_cached_slow(MemoryRegionCache *cache, hwaddr offset, const void *bytes, hwaddr length);

/* Retained LGPL-2.1-or-later declaration/wrapper templates, audited separately. */
#define SUFFIX
#define ARG1 as
#define ARG1_DECL AddressSpace *as
#include "exec/memory_ldst.h.inc"
#define SUFFIX
#define ARG1 as
#define ARG1_DECL AddressSpace *as
#include "exec/memory_ldst_phys.h.inc"
#define SUFFIX _cached_slow
#define ARG1 cache
#define ARG1_DECL MemoryRegionCache *cache
#include "exec/memory_ldst.h.inc"
#endif
