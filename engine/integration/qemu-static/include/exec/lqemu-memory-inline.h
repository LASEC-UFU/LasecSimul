/* Inline memory operations for the LQEMU MCU interface.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * RCU/view lifetimes, cached offsets and result-pointer conventions are kept.
 */
#ifndef LQEMU_MEMORY_INLINE_H
#define LQEMU_MEMORY_INLINE_H
#ifdef CONFIG_FUZZ
void fuzz_dma_read_cb(size_t offset, size_t length, MemoryRegion *region);
#else
static inline void fuzz_dma_read_cb(size_t offset, size_t length, MemoryRegion *region)
{ (void)offset; (void)length; (void)region; }
#endif

static inline void iommu_notifier_init(IOMMUNotifier *observer, IOMMUNotify callback,
    IOMMUNotifierFlag flags, hwaddr first, hwaddr last, int index)
{
    observer->start=first; observer->end=last; observer->iommu_idx=index;
    observer->notifier_flags=flags; observer->notify=callback;
}
static inline void ram_discard_listener_init(RamDiscardListener *observer,
    NotifyRamPopulate populated, NotifyRamDiscard discarded, bool double_discard)
{
    observer->double_discard_supported=double_discard;
    observer->notify_discard=discarded; observer->notify_populate=populated;
}
static inline void memory_region_devices_changed(void)
{ qatomic_set(&memory_region_device_epoch, 1 + qatomic_read(&memory_region_device_epoch)); }
static inline FlatView *address_space_to_flatview(AddressSpace *space)
{ return qatomic_rcu_read(&space->current_map); }
static inline bool memory_region_is_ram(MemoryRegion *region) { return region->ram; }
static inline bool memory_region_is_romd(MemoryRegion *region) { return region->romd_mode && region->rom_device; }
static inline bool memory_region_is_rom(MemoryRegion *region) { return region->readonly && region->ram; }
static inline bool memory_region_is_nonvolatile(MemoryRegion *region) { return region->nonvolatile; }
static inline bool memory_region_has_ram_discard_manager(MemoryRegion *region)
{ return memory_region_get_ram_discard_manager(region) != NULL; }
static inline IOMMUMemoryRegion *memory_region_get_iommu(MemoryRegion *region)
{
    while (region->alias != NULL) { region=region->alias; }
    return region->is_iommu ? (IOMMUMemoryRegion *)region : NULL;
}
static inline IOMMUMemoryRegionClass *memory_region_get_iommu_class_nocheck(IOMMUMemoryRegion *region)
{
    ObjectClass *klass=((Object *)region)->class;
    return (IOMMUMemoryRegionClass *)klass;
}
#define memory_region_is_iommu(region) (memory_region_get_iommu(region) != NULL)

/* The public equality contract omits the separate unmergeable policy flag. */
static inline bool MemoryRegionSection_eq(MemoryRegionSection *left, MemoryRegionSection *right)
{
    if (left->mr != right->mr || left->fv != right->fv) { return false; }
    return int128_eq(left->size,right->size) &&
        left->offset_within_address_space==right->offset_within_address_space &&
        left->offset_within_region==right->offset_within_region &&
        left->nonvolatile==right->nonvolatile && left->readonly==right->readonly;
}
static inline bool memory_access_is_direct(MemoryRegion *region, bool write)
{
    if (!write && memory_region_is_romd(region)) { return true; }
    if (!region->ram || region->ram_device) { return false; }
    return !write || (!region->readonly && !region->rom_device);
}
static inline MemoryRegion *address_space_translate(AddressSpace *space, hwaddr offset,
    hwaddr *relative, hwaddr *extent, bool write, MemTxAttrs attrs)
{
    FlatView *snapshot=address_space_to_flatview(space);
    return flatview_translate(snapshot,offset,relative,extent,write,attrs);
}

static inline __attribute__((__always_inline__)) MemTxResult address_space_read(
    AddressSpace *space, hwaddr offset, MemTxAttrs attrs, void *bytes, hwaddr length)
{
    if (!__builtin_constant_p(length)) {
        return address_space_read_full(space,offset,attrs,bytes,length);
    }
    if (!length) { return MEMTX_OK; }
    RCU_READ_LOCK_GUARD();
    FlatView *snapshot=address_space_to_flatview(space);
    hwaddr relative, extent=length;
    MemoryRegion *region=flatview_translate(snapshot,offset,&relative,&extent,false,attrs);
    if (extent != length || !memory_access_is_direct(region,false)) {
        return flatview_read_continue(snapshot,offset,attrs,bytes,length,relative,extent,region);
    }
    memcpy(bytes,qemu_map_ram_ptr(region->ram_block,relative),length);
    return MEMTX_OK;
}
static inline void address_space_cache_init_empty(MemoryRegionCache *cache)
{ cache->fv=NULL; cache->mrs.mr=NULL; }
static inline MemTxResult address_space_read_cached(MemoryRegionCache *cache,
    hwaddr offset, void *bytes, hwaddr length)
{
    assert(offset < cache->len && length <= cache->len-offset);
    fuzz_dma_read_cb(cache->xlat+offset,length,cache->mrs.mr);
    if (!cache->ptr) { return address_space_read_cached_slow(cache,offset,bytes,length); }
    memcpy(bytes,cache->ptr+offset,length);
    return MEMTX_OK;
}
static inline MemTxResult address_space_write_cached(MemoryRegionCache *cache,
    hwaddr offset, const void *bytes, hwaddr length)
{
    assert(offset < cache->len && length <= cache->len-offset);
    if (!cache->ptr) { return address_space_write_cached_slow(cache,offset,bytes,length); }
    memcpy(cache->ptr+offset,bytes,length);
    return MEMTX_OK;
}
/* Direct scalar cache accesses preserve the caller's result storage. */
static inline uint8_t address_space_ldub_cached(MemoryRegionCache *cache, hwaddr offset,
    MemTxAttrs attrs, MemTxResult *result)
{
    assert(offset < cache->len);
    return cache->ptr ? cache->ptr[offset] : address_space_ldub_cached_slow(cache,offset,attrs,result);
}
static inline void address_space_stb_cached(MemoryRegionCache *cache, hwaddr offset,
    uint8_t value, MemTxAttrs attrs, MemTxResult *result)
{
    assert(offset < cache->len);
    if (cache->ptr) { cache->ptr[offset]=value; }
    else { address_space_stb_cached_slow(cache,offset,value,attrs,result); }
}

/* Retained LGPL-2.1-or-later cache/physical-width templates. */
#define ENDIANNESS _le
#include "exec/memory_ldst_cached.h.inc"
#define ENDIANNESS _be
#include "exec/memory_ldst_cached.h.inc"
#define SUFFIX _cached
#define ARG1 cache
#define ARG1_DECL MemoryRegionCache *cache
#include "exec/memory_ldst_phys.h.inc"

#ifdef COMPILING_PER_TARGET
static inline MemOp devend_memop(enum device_endian order)
{
#if HOST_BIG_ENDIAN != TARGET_BIG_ENDIAN
    const MemOp native=MO_BSWAP;
#else
    const MemOp native=0;
#endif
    QEMU_BUILD_BUG_ON(DEVICE_HOST_ENDIAN != DEVICE_BIG_ENDIAN && DEVICE_HOST_ENDIAN != DEVICE_LITTLE_ENDIAN);
    if (order==DEVICE_BIG_ENDIAN) { return DEVICE_HOST_ENDIAN==DEVICE_BIG_ENDIAN ? 0 : MO_BSWAP; }
    if (order==DEVICE_LITTLE_ENDIAN) { return DEVICE_HOST_ENDIAN==DEVICE_LITTLE_ENDIAN ? 0 : MO_BSWAP; }
    return native;
}
#endif
#endif
