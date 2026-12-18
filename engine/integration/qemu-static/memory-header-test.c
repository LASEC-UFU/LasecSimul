/* Runtime oracle for public memory declarations and inline access paths.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu-main.h"
#include "sysemu/sysemu.h"
#include "sysemu/runstate.h"
#include "exec/memory.h"
#include "exec/address-spaces.h"
#include "exec/memory-internal.h"
#include "qapi/error.h"

static unsigned checks;
static uint64_t digest = UINT64_C(1469598103934665603);
#define CHECK(v) do { if (!(v)) { fprintf(stderr, "header contract failed: %s:%d\n", #v, __LINE__); abort(); } checks++; } while (0)
static void hash(uint64_t value)
{ for (unsigned i=0; i<8; i++) { digest = (digest ^ (value & 255)) * UINT64_C(1099511628211); value >>= 8; } }
static void layout(void)
{
    bool first = true;
    printf("memory header layout: {");
#define ABI_ITEM(name, value) do { printf("%s\"%s\":%zu", first ? "" : ",", name, (size_t)(value)); first=false; } while(0)
#define ABI_SIZE(type) ABI_ITEM(#type, sizeof(type))
#define ABI_FIELD(type, field) ABI_ITEM(#type "." #field, offsetof(type, field))
    ABI_SIZE(MemoryRegion); ABI_SIZE(MemoryRegionOps); ABI_SIZE(MemoryRegionSection); ABI_SIZE(MemoryListener);
    ABI_SIZE(AddressSpace); ABI_SIZE(FlatView); ABI_SIZE(MemoryRegionCache); ABI_SIZE(IOMMUTLBEntry);
    ABI_SIZE(IOMMUNotifier); ABI_SIZE(IOMMUMemoryRegion); ABI_SIZE(IOMMUMemoryRegionClass);
    ABI_SIZE(RamDiscardListener); ABI_SIZE(RamDiscardManagerClass);
    ABI_SIZE(ReservedRegion); ABI_SIZE(MemoryRegionClass); ABI_SIZE(AddressSpaceMapClient); ABI_SIZE(IOMMUTLBEvent);
    ABI_FIELD(ReservedRegion, range); ABI_FIELD(ReservedRegion, type); ABI_FIELD(MemoryRegionClass, parent_class);
    ABI_FIELD(AddressSpaceMapClient, bh); ABI_FIELD(AddressSpaceMapClient, link);
    ABI_FIELD(IOMMUTLBEvent, type); ABI_FIELD(IOMMUTLBEvent, entry);
    ABI_FIELD(MemoryRegion, parent_obj); ABI_FIELD(MemoryRegion, romd_mode); ABI_FIELD(MemoryRegion, ram);
    ABI_FIELD(MemoryRegion, subpage); ABI_FIELD(MemoryRegion, readonly); ABI_FIELD(MemoryRegion, nonvolatile);
    ABI_FIELD(MemoryRegion, rom_device); ABI_FIELD(MemoryRegion, flush_coalesced_mmio); ABI_FIELD(MemoryRegion, unmergeable);
    ABI_FIELD(MemoryRegion, dirty_log_mask); ABI_FIELD(MemoryRegion, is_iommu); ABI_FIELD(MemoryRegion, ram_block);
    ABI_FIELD(MemoryRegion, owner); ABI_FIELD(MemoryRegion, dev); ABI_FIELD(MemoryRegion, ops); ABI_FIELD(MemoryRegion, opaque);
    ABI_FIELD(MemoryRegion, container); ABI_FIELD(MemoryRegion, mapped_via_alias); ABI_FIELD(MemoryRegion, size); ABI_FIELD(MemoryRegion, addr);
    ABI_FIELD(MemoryRegion, destructor); ABI_FIELD(MemoryRegion, align); ABI_FIELD(MemoryRegion, terminates); ABI_FIELD(MemoryRegion, ram_device);
    ABI_FIELD(MemoryRegion, enabled); ABI_FIELD(MemoryRegion, warning_printed); ABI_FIELD(MemoryRegion, vga_logging_count);
    ABI_FIELD(MemoryRegion, alias); ABI_FIELD(MemoryRegion, alias_offset); ABI_FIELD(MemoryRegion, priority); ABI_FIELD(MemoryRegion, subregions);
    ABI_FIELD(MemoryRegion, subregions_link); ABI_FIELD(MemoryRegion, coalesced); ABI_FIELD(MemoryRegion, name);
    ABI_FIELD(MemoryRegion, ioeventfd_nb); ABI_FIELD(MemoryRegion, ioeventfds); ABI_FIELD(MemoryRegion, rdm);
    ABI_FIELD(MemoryRegion, disable_reentrancy_guard); ABI_FIELD(MemoryRegion, lockless_io); ABI_FIELD(MemoryRegion, plain_io32);
    ABI_FIELD(MemoryRegion, plain_io_sizes); ABI_FIELD(MemoryRegion, undoable_access);
    ABI_FIELD(MemoryRegionOps, read); ABI_FIELD(MemoryRegionOps, write); ABI_FIELD(MemoryRegionOps, read_with_attrs);
    ABI_FIELD(MemoryRegionOps, write_with_attrs); ABI_FIELD(MemoryRegionOps, endianness); ABI_FIELD(MemoryRegionOps, valid); ABI_FIELD(MemoryRegionOps, impl);
    ABI_FIELD(MemoryRegionOps, valid.min_access_size); ABI_FIELD(MemoryRegionOps, valid.max_access_size);
    ABI_FIELD(MemoryRegionOps, valid.unaligned); ABI_FIELD(MemoryRegionOps, valid.accepts);
    ABI_FIELD(MemoryRegionOps, impl.min_access_size); ABI_FIELD(MemoryRegionOps, impl.max_access_size); ABI_FIELD(MemoryRegionOps, impl.unaligned);
    ABI_FIELD(MemoryRegionSection, size); ABI_FIELD(MemoryRegionSection, mr); ABI_FIELD(MemoryRegionSection, fv);
    ABI_FIELD(MemoryRegionSection, offset_within_region); ABI_FIELD(MemoryRegionSection, offset_within_address_space);
    ABI_FIELD(MemoryRegionSection, readonly); ABI_FIELD(MemoryRegionSection, nonvolatile); ABI_FIELD(MemoryRegionSection, unmergeable);
    ABI_FIELD(AddressSpace, rcu); ABI_FIELD(AddressSpace, name); ABI_FIELD(AddressSpace, root); ABI_FIELD(AddressSpace, current_map);
    ABI_FIELD(AddressSpace, ioeventfd_nb); ABI_FIELD(AddressSpace, ioeventfd_notifiers); ABI_FIELD(AddressSpace, ioeventfds);
    ABI_FIELD(AddressSpace, listeners); ABI_FIELD(AddressSpace, address_spaces_link); ABI_FIELD(AddressSpace, max_bounce_buffer_size);
    ABI_FIELD(AddressSpace, bounce_buffer_size); ABI_FIELD(AddressSpace, map_client_list_lock); ABI_FIELD(AddressSpace, map_client_list);
    ABI_FIELD(FlatView, rcu); ABI_FIELD(FlatView, ref); ABI_FIELD(FlatView, ranges); ABI_FIELD(FlatView, nr);
    ABI_FIELD(FlatView, nr_allocated); ABI_FIELD(FlatView, dispatch); ABI_FIELD(FlatView, root);
    ABI_FIELD(MemoryRegionCache, ptr); ABI_FIELD(MemoryRegionCache, xlat); ABI_FIELD(MemoryRegionCache, len);
    ABI_FIELD(MemoryRegionCache, fv); ABI_FIELD(MemoryRegionCache, mrs); ABI_FIELD(MemoryRegionCache, is_write);
    ABI_FIELD(MemoryListener, begin); ABI_FIELD(MemoryListener, commit); ABI_FIELD(MemoryListener, region_add);
    ABI_FIELD(MemoryListener, region_del); ABI_FIELD(MemoryListener, region_nop); ABI_FIELD(MemoryListener, log_start);
    ABI_FIELD(MemoryListener, log_stop); ABI_FIELD(MemoryListener, log_sync); ABI_FIELD(MemoryListener, log_sync_global);
    ABI_FIELD(MemoryListener, log_clear); ABI_FIELD(MemoryListener, log_global_start); ABI_FIELD(MemoryListener, log_global_stop);
    ABI_FIELD(MemoryListener, log_global_after_sync); ABI_FIELD(MemoryListener, eventfd_add); ABI_FIELD(MemoryListener, eventfd_del);
    ABI_FIELD(MemoryListener, coalesced_io_add); ABI_FIELD(MemoryListener, coalesced_io_del); ABI_FIELD(MemoryListener, priority);
    ABI_FIELD(MemoryListener, name); ABI_FIELD(MemoryListener, address_space); ABI_FIELD(MemoryListener, link); ABI_FIELD(MemoryListener, link_as);
    ABI_FIELD(IOMMUTLBEntry, target_as); ABI_FIELD(IOMMUTLBEntry, iova); ABI_FIELD(IOMMUTLBEntry, translated_addr);
    ABI_FIELD(IOMMUTLBEntry, addr_mask); ABI_FIELD(IOMMUTLBEntry, perm);
    ABI_FIELD(IOMMUNotifier, notify); ABI_FIELD(IOMMUNotifier, notifier_flags); ABI_FIELD(IOMMUNotifier, start);
    ABI_FIELD(IOMMUNotifier, end); ABI_FIELD(IOMMUNotifier, iommu_idx); ABI_FIELD(IOMMUNotifier, node);
    ABI_FIELD(IOMMUMemoryRegion, parent_obj); ABI_FIELD(IOMMUMemoryRegion, iommu_notify); ABI_FIELD(IOMMUMemoryRegion, iommu_notify_flags);
    ABI_FIELD(IOMMUMemoryRegionClass, parent_class); ABI_FIELD(IOMMUMemoryRegionClass, translate); ABI_FIELD(IOMMUMemoryRegionClass, get_min_page_size);
    ABI_FIELD(IOMMUMemoryRegionClass, notify_flag_changed); ABI_FIELD(IOMMUMemoryRegionClass, replay); ABI_FIELD(IOMMUMemoryRegionClass, get_attr);
    ABI_FIELD(IOMMUMemoryRegionClass, attrs_to_index); ABI_FIELD(IOMMUMemoryRegionClass, num_indexes);
    ABI_FIELD(RamDiscardListener, notify_populate); ABI_FIELD(RamDiscardListener, notify_discard); ABI_FIELD(RamDiscardListener, double_discard_supported);
    ABI_FIELD(RamDiscardListener, section); ABI_FIELD(RamDiscardListener, next);
    ABI_FIELD(RamDiscardManagerClass, parent_class); ABI_FIELD(RamDiscardManagerClass, get_min_granularity);
    ABI_FIELD(RamDiscardManagerClass, is_populated); ABI_FIELD(RamDiscardManagerClass, replay_populated);
    ABI_FIELD(RamDiscardManagerClass, replay_discarded); ABI_FIELD(RamDiscardManagerClass, register_listener); ABI_FIELD(RamDiscardManagerClass, unregister_listener);
#undef ABI_FIELD
#undef ABI_SIZE
#undef ABI_ITEM
    printf("}\n");
}
static unsigned mmio_calls;
static bool reject_mmio;
static MemTxAttrs mmio_attrs;
static unsigned mmio_writes;
static uint64_t mmio_write_value;
static MemTxResult header_mmio(void *context, hwaddr address, uint64_t *value, unsigned size, MemTxAttrs attrs)
{ mmio_calls++; mmio_attrs=attrs; *value = 0x12345678; return reject_mmio ? MEMTX_ACCESS_ERROR : MEMTX_OK; }
static void header_write(void *context, hwaddr address, uint64_t value, unsigned size)
{ mmio_writes++; mmio_write_value=value; }
static void cache_widths(void)
{
    uint8_t bytes[32];
    MemoryRegionCache cache = { .ptr = bytes, .len = sizeof(bytes) };
    for (unsigned big=0; big<2; big++) {
        for (unsigned width=1; width<=8; width*=2) {
            for (unsigned offset=0; offset<3; offset++) {
                memset(bytes, 0xa5, sizeof(bytes));
                uint64_t value = UINT64_C(0x123456789abcdef0);
                MemTxResult result = MEMTX_ERROR;
                if (width==1) address_space_stb_cached(&cache, offset, value, MEMTXATTRS_UNSPECIFIED, &result);
                else if (width==2) { if(big) address_space_stw_be_cached(&cache, offset, value, MEMTXATTRS_UNSPECIFIED, &result); else address_space_stw_le_cached(&cache, offset, value, MEMTXATTRS_UNSPECIFIED, &result); }
                else if (width==4) { if(big) address_space_stl_be_cached(&cache, offset, value, MEMTXATTRS_UNSPECIFIED, &result); else address_space_stl_le_cached(&cache, offset, value, MEMTXATTRS_UNSPECIFIED, &result); }
                else { if(big) address_space_stq_be_cached(&cache, offset, value, MEMTXATTRS_UNSPECIFIED, &result); else address_space_stq_le_cached(&cache, offset, value, MEMTXATTRS_UNSPECIFIED, &result); }
                CHECK(result==MEMTX_ERROR);
                uint64_t expected = width==8 ? value : value & ((UINT64_C(1)<<(width*8))-1);
                for (unsigned byte=0; byte<sizeof(bytes); byte++) {
                    uint8_t want = 0xa5;
                    if(byte>=offset && byte<offset+width) want = value >> ((big ? width-1-(byte-offset) : byte-offset)*8);
                    CHECK(bytes[byte]==want);
                }
                uint64_t read;
                if(width==1) read=address_space_ldub_cached(&cache, offset, MEMTXATTRS_UNSPECIFIED, &result);
                else if(width==2) read=big ? address_space_lduw_be_cached(&cache, offset, MEMTXATTRS_UNSPECIFIED, &result) : address_space_lduw_le_cached(&cache, offset, MEMTXATTRS_UNSPECIFIED, &result);
                else if(width==4) read=big ? address_space_ldl_be_cached(&cache, offset, MEMTXATTRS_UNSPECIFIED, &result) : address_space_ldl_le_cached(&cache, offset, MEMTXATTRS_UNSPECIFIED, &result);
                else read=big ? address_space_ldq_be_cached(&cache, offset, MEMTXATTRS_UNSPECIFIED, &result) : address_space_ldq_le_cached(&cache, offset, MEMTXATTRS_UNSPECIFIED, &result);
                CHECK(read==expected && result==MEMTX_ERROR); hash(read);
            }
        }
    }
    uint8_t source[] = {1,2,3,4}, target[4]={0};
    CHECK(address_space_write_cached(&cache, 7, source, 4)==MEMTX_OK);
    CHECK(address_space_read_cached(&cache, 7, target, 4)==MEMTX_OK && !memcmp(source,target,4));
    address_space_stb_cached(&cache,0,0x71,MEMTXATTRS_UNSPECIFIED,NULL);
    CHECK(address_space_ldub_cached(&cache,0,MEMTXATTRS_UNSPECIFIED,NULL)==0x71);
    address_space_cache_init_empty(&cache);
    CHECK(!cache.mrs.mr && !cache.fv && cache.ptr==bytes && cache.len==sizeof(bytes));
}
static void predicates(void)
{
    MemoryRegion region={0};
    for(unsigned flags=0;flags<64;flags++) {
        region.ram=flags&1; region.ram_device=!!(flags&2); region.rom_device=!!(flags&4);
        region.romd_mode=!!(flags&8); region.readonly=!!(flags&16);
        region.nonvolatile=!!(flags&32);
        hash(memory_region_is_ram(&region)); hash(memory_region_is_romd(&region));
        hash(memory_region_is_rom(&region)); hash(memory_region_is_nonvolatile(&region));
        hash(memory_access_is_direct(&region,false)); hash(memory_access_is_direct(&region,true));
    }
    MemoryRegionSection a={.mr=&region,.size=int128_make64(12)}, b=a;
    CHECK(MemoryRegionSection_eq(&a,&b)); b.unmergeable=true;
    CHECK(MemoryRegionSection_eq(&a,&b)); b.readonly=true;
    CHECK(!MemoryRegionSection_eq(&a,&b)); b=a; b.size=int128_make64(13);
    CHECK(!MemoryRegionSection_eq(&a,&b));
    b=a; b.mr=NULL; CHECK(!MemoryRegionSection_eq(&a,&b));
    b=a; b.fv=(FlatView *)(uintptr_t)1; CHECK(!MemoryRegionSection_eq(&a,&b));
    b=a; b.offset_within_region=1; CHECK(!MemoryRegionSection_eq(&a,&b));
    b=a; b.offset_within_address_space=1; CHECK(!MemoryRegionSection_eq(&a,&b));
    b=a; b.nonvolatile=true; CHECK(!MemoryRegionSection_eq(&a,&b));
    IOMMUNotifier notifier={0};
    notifier.node.le_next=(IOMMUNotifier *)(uintptr_t)1;
    iommu_notifier_init(&notifier,NULL,IOMMU_NOTIFIER_MAP,0x100,0x1ff,2);
    CHECK(!notifier.notify && notifier.notifier_flags==IOMMU_NOTIFIER_MAP && notifier.start==0x100 && notifier.end==0x1ff && notifier.iommu_idx==2);
    CHECK(notifier.node.le_next==(IOMMUNotifier *)(uintptr_t)1);
    RamDiscardListener listener={0}; listener.section=(MemoryRegionSection *)(uintptr_t)1;
    ram_discard_listener_init(&listener,NULL,NULL,true);
    CHECK(!listener.notify_populate && !listener.notify_discard && listener.double_discard_supported && listener.section==(MemoryRegionSection *)(uintptr_t)1);
    IOMMUMemoryRegion iommu={0}; iommu.parent_obj.is_iommu=true;
    iommu.parent_obj.parent_obj.class=object_class_by_name(TYPE_IOMMU_MEMORY_REGION);
    MemoryRegion aliases[2]={{.alias=&iommu.parent_obj},{.alias=&aliases[0]}};
    CHECK(memory_region_get_iommu(&aliases[1])==&iommu);
    CHECK(memory_region_is_iommu(&aliases[1]));
    CHECK(memory_region_get_iommu(&region)==NULL);
    CHECK(memory_region_get_iommu_class_nocheck(&iommu)==(IOMMUMemoryRegionClass *)iommu.parent_obj.parent_obj.class);
    uint64_t saved=qatomic_read(&memory_region_device_epoch);
    qatomic_set(&memory_region_device_epoch,UINT64_MAX);
    memory_region_devices_changed(); CHECK(qatomic_read(&memory_region_device_epoch)==0);
    qatomic_set(&memory_region_device_epoch,saved);
    hash(devend_memop(DEVICE_NATIVE_ENDIAN)); hash(devend_memop(DEVICE_LITTLE_ENDIAN)); hash(devend_memop(DEVICE_BIG_ENDIAN));
}
static void mapped_reads(void)
{
    static MemoryRegion top,ram,mmio;
    static AddressSpace as;
    static const MemoryRegionOps ops={.read_with_attrs=header_mmio,.write=header_write,.endianness=DEVICE_LITTLE_ENDIAN,
        .valid={.min_access_size=1,.max_access_size=8},.impl={.min_access_size=1,.max_access_size=8}};
    memory_region_init(&top,NULL,"header-root",0x4000);
    CHECK(memory_region_init_ram_nomigrate(&ram,NULL,"header-ram",0x1000,&error_abort));
    memory_region_init_io(&mmio,NULL,&ops,NULL,"header-mmio",0x1000);
    memory_region_add_subregion(&top,0,&ram); memory_region_add_subregion(&top,0x2000,&mmio);
    address_space_init(&as,&top,"header-space");
    memset(memory_region_get_ram_ptr(&ram),0x37,0x1000);
    uint32_t value=0; volatile hwaddr variable=4;
    CHECK(address_space_read(&as,0x20,MEMTXATTRS_UNSPECIFIED,&value,4)==MEMTX_OK && value==0x37373737);
    value=0; CHECK(address_space_read(&as,0x20,MEMTXATTRS_UNSPECIFIED,&value,variable)==MEMTX_OK && value==0x37373737);
    MemTxAttrs attrs={.secure=1,.requester_id=0x31};
    value=0; CHECK(address_space_read(&as,0x2000,attrs,&value,4)==MEMTX_OK && value==0x12345678);
    CHECK(mmio_attrs.secure && mmio_attrs.requester_id==0x31);
    reject_mmio=true; value=0;
    CHECK(address_space_read(&as,0x2000,MEMTXATTRS_UNSPECIFIED,&value,4)==MEMTX_ACCESS_ERROR && value==0x12345678);
    unsigned before=mmio_calls; value=0x55;
    CHECK(address_space_read(&as,0x2000,MEMTXATTRS_UNSPECIFIED,&value,0)==MEMTX_OK && value==0x55 && mmio_calls==before);
    variable=0; CHECK(address_space_read(&as,0x2000,MEMTXATTRS_UNSPECIFIED,&value,variable)==MEMTX_OK && value==0x55 && mmio_calls==before);
    uint8_t crossing[4]={1,1,1,1};
    CHECK(address_space_read(&as,0xffe,MEMTXATTRS_UNSPECIFIED,crossing,4)==MEMTX_DECODE_ERROR);
    CHECK(crossing[0]==0x37 && crossing[1]==0x37 && crossing[2]==0 && crossing[3]==0);
    MemoryRegionCache cache;
    CHECK(address_space_cache_init(&cache,&as,0x2000,0x100,false)==0x100 && !cache.ptr);
    MemTxResult result=MEMTX_OK;
    CHECK(address_space_ldub_cached(&cache,0,MEMTXATTRS_UNSPECIFIED,&result)==0x78 && result==MEMTX_ACCESS_ERROR);
    CHECK(address_space_ldub_cached(&cache,0,MEMTXATTRS_UNSPECIFIED,NULL)==0x78);
    value=0; CHECK(address_space_read_cached(&cache,0,&value,4)==MEMTX_ACCESS_ERROR && value==0x12345678);
    address_space_cache_destroy(&cache);
    CHECK(address_space_cache_init(&cache,&as,0x2000,0x100,true)==0x100 && !cache.ptr);
    value=0x44332211;
    CHECK(address_space_write_cached(&cache,0,&value,4)==MEMTX_OK && mmio_writes==1 && mmio_write_value==value);
    address_space_cache_destroy(&cache);
    memory_region_del_subregion(&top,&ram); memory_region_del_subregion(&top,&mmio); address_space_destroy(&as);
}
int qemu_default_main(void)
{ int result=qemu_main_loop(); qemu_cleanup(result); return result; }
int (*qemu_main)(void)=qemu_default_main;
int main(int argc,char **argv)
{
    qemu_init(argc,argv); layout(); cache_widths(); predicates(); mapped_reads();
    printf("memory header contracts: %u checks digest=%016" PRIx64 "\n",checks,digest); fflush(stdout);
    qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT); return qemu_default_main();
}
