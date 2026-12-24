/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu/main-loop.h"
#include "qemu/module.h"
#include "exec/exec-all.h"
#include "exec/tb-flush.h"
#include "host_map.h"

#define TYPE_HOST_MAPPING "lqemu-tcg-host-mapping"
#ifdef LQEMU_TCG_SHARED_MAP_EXPERIMENT
#define TYPE_HOST_BACKING "lqemu-tcg-host-backing"
typedef struct LqTcgHostBacking {
    Object parent;MemoryRegion memory;
    void *host;uint32_t size;struct LqTcgHostBacking *next;ObjectFree *release;
} LqTcgHostBacking;
/* Native QOM/FlatView finalizers and this registry are serialized by BQL.
 * The list owns no reference: maps/old FlatViews keep each backing alive. */
static LqTcgHostBacking *backings;
static void backing_free(void *opaque)
{
    g_assert(bql_locked());LqTcgHostBacking *backing=opaque;
    LqTcgHostBacking **link=&backings;while(*link!=backing){g_assert(*link);link=&(*link)->next;}*link=backing->next;
    ObjectFree *release=backing->release;release(opaque);
}
static LqTcgHostBacking *backing_get(void *host,uint32_t size)
{
    g_assert(bql_locked());
#ifndef LQEMU_TCG_SHARED_SEPARATE_BLOCK_CONTROL
    for(LqTcgHostBacking *at=backings;at;at=at->next)if(at->host==host && at->size==size){object_ref(OBJECT(at));return at;}
#endif
    LqTcgHostBacking *backing=(void *)object_new(TYPE_HOST_BACKING);
    backing->release=OBJECT(backing)->free;OBJECT(backing)->free=backing_free;
    backing->host=host;backing->size=size;
    memory_region_init_ram_ptr(&backing->memory,OBJECT(backing),"shared-backing",size,host);
    backing->next=backings;backings=backing;return backing;
}
#endif
struct LqTcgHostMapping {
    Object parent;
    MemoryRegion memory;
    LqTcgHostRegion mmio;
    uint32_t base,size;
    unsigned access;
    void *host;
    LqTcgHostMapReceipt *receipt;
    ObjectFree *release;
    LqTcgHostMapping *next;
#ifdef LQEMU_TCG_SHARED_MAP_EXPERIMENT
    LqTcgHostBacking *backing;
#endif
};
static __thread LqTcgHostMap *maps;
static void complete(LqTcgHostMapReceipt *receipt)
{qatomic_store_release(&receipt->state,2);}
static void mapping_free(void *opaque)
{
    LqTcgHostMapping *region=opaque;LqTcgHostMapReceipt *receipt=region->receipt;
    ObjectFree *release=region->release;
#ifdef LQEMU_TCG_SHARED_MAP_EXPERIMENT
    LqTcgHostBacking *backing=region->backing;
#endif
    release(opaque);
#ifdef LQEMU_TCG_SHARED_MAP_EXPERIMENT
    if(backing)object_unref(OBJECT(backing));
#endif
    /* QOM already finalized the child MR and queued its RAMBlock callback.
     * A separate later grace period covers those and historical FlatViews. */
    if(receipt && qatomic_fetch_dec(&receipt->pending)==1)call_rcu(receipt,complete,rcu);
}
static void register_type(void)
{
    static const TypeInfo type={.name=TYPE_HOST_MAPPING,.parent=TYPE_OBJECT,.instance_size=sizeof(LqTcgHostMapping)};
    type_register_static(&type);
#ifdef LQEMU_TCG_SHARED_MAP_EXPERIMENT
    static const TypeInfo backing={.name=TYPE_HOST_BACKING,.parent=TYPE_OBJECT,.instance_size=sizeof(LqTcgHostBacking)};
    type_register_static(&backing);
#endif
}
type_init(register_type)
static bool owner(LqTcgHostMap *map)
{
    CPUState *cpu=map && map->io?map->io->cpu:NULL;
    return cpu && current_cpu==cpu && qemu_cpu_is_self(cpu) && bql_locked() && !cpu->running && !map->io->active;
}
int lq_tcg_host_map_init(LqTcgHostMap *map,LqTcgHostIo *io)
{
    LqTcgHostMap candidate={.io=io};
    if(!map || !owner(&candidate) || map->registered)return -EINVAL;
    CPUState *cpu=io->cpu;
    if(cpu->num_ases!=1 || !cpu->as || cpu->as->root!=cpu->memory)return -ENOTSUP;
    for(LqTcgHostMap *at=maps;at;at=at->next)if(at->io->cpu==cpu)return -EEXIST;
    candidate.root=cpu->memory;candidate.registered=true;candidate.next=maps;*map=candidate;maps=map;return 0;
}
int lq_tcg_host_map_add(LqTcgHostMap *map,uint32_t base,uint32_t size,void *host,unsigned access)
{
    if(!owner(map) || !map->registered || !size || !access || (access&~7u) ||
       (uint64_t)base+size>(UINT64_C(1)<<32) || (!host && (access&4)))return -EINVAL;
    if(host && size>UINTPTR_MAX-(uintptr_t)host)return -ERANGE;
    MemoryRegionSection section=memory_region_find(map->root,base,size);
    if(section.mr){memory_region_unref(section.mr);return -EEXIST;}
    for(LqTcgHostMap *other=maps;other;other=other->next)for(LqTcgHostMapping *at=other->regions;at;at=at->next) {
        if(host && at->host && (uintptr_t)host<(uintptr_t)at->host+at->size &&
           (uintptr_t)at->host<(uintptr_t)host+size && ((access|at->access)&2)){
#ifdef LQEMU_TCG_SHARED_MAP_EXPERIMENT
            if(host==at->host && size==at->size)continue;
#endif
            return -ENOTSUP;
        }
    }
    LqTcgHostMapping *region=(void *)object_new(TYPE_HOST_MAPPING);
    region->release=OBJECT(region)->free;OBJECT(region)->free=mapping_free;
    region->base=base;region->size=size;region->host=host;region->access=access;
    if(host) {
#ifdef LQEMU_TCG_SHARED_MAP_EXPERIMENT
        region->backing=backing_get(host,size);
        /* Terminating RAM view of the SAME native RAMBlock, with its own MR
         * owner. Unlike an alias (flattened into its target), historical
         * FlatViews keep THIS mapping alive. Only backing owns/free()s the
         * RAMBlock; mapping_free drops its ref before queuing the receipt.
         * This mirrors native init_ram_ptr's RAM fields except allocation
         * and destructor, which stay with the independent backing object. */
        memory_region_init(&region->memory,OBJECT(region),"ram-view",size);
        region->memory.ram=true;region->memory.terminates=true;
        region->memory.ram_block=region->backing->memory.ram_block;
#else
        memory_region_init_ram_ptr(&region->memory,OBJECT(region),"backing",size,host);
#endif
        memory_region_set_readonly(&region->memory,!(access&2));
    } else {
        bool ready=lq_tcg_host_region_init(&region->mmio,map->io,base,size,access);g_assert(ready);
        memory_region_init_io(&region->memory,OBJECT(region),&lq_tcg_host_region_ops,&region->mmio,"mmio",size);
    }
    region->next=map->regions;map->regions=region;
    memory_region_add_subregion(map->root,base,&region->memory);tlb_flush(map->io->cpu);tb_flush(map->io->cpu);return 0;
}
MemoryRegion *lq_tcg_host_map_region(LqTcgHostMap *map,uint32_t base)
{
    if(!owner(map) || !map->registered)return NULL;
    for(LqTcgHostMapping *at=map->regions;at;at=at->next)if(at->base==base)return &at->memory;
    return NULL;
}
int lq_tcg_host_map_close(LqTcgHostMap *map,LqTcgHostMapReceipt *receipt)
{
    if(!receipt || !owner(map) || !map->registered)return -EINVAL;
    if(qatomic_read(&receipt->state))return -EBUSY;
    unsigned count=0;for(LqTcgHostMapping *at=map->regions;at;at=at->next)++count;
    receipt->pending=count;qatomic_set(&receipt->state,1);
    LqTcgHostMap **link=&maps;while(*link!=map){g_assert(*link);link=&(*link)->next;}*link=map->next;
    LqTcgHostMapping *region=map->regions;
    while(region) {
        LqTcgHostMapping *next=region->next;region->receipt=receipt;
        memory_region_del_subregion(map->root,&region->memory);object_unref(OBJECT(region));region=next;
    }
    tlb_flush(map->io->cpu);tb_flush(map->io->cpu);*map=(LqTcgHostMap){0};
    if(!count)call_rcu(receipt,complete,rcu);
    return 0;
}
bool lq_tcg_host_map_reclaimed(const LqTcgHostMapReceipt *receipt)
{return receipt && qatomic_load_acquire(&receipt->state)==2;}
bool lq_tcg_host_map_permissions(CPUState *cpu,uint32_t physical,unsigned size,unsigned needed,unsigned *access,uint32_t *page_size)
{
    LqTcgHostMap *map=maps;while(map && map->io->cpu!=cpu)map=map->next;
    if(!map)return true;
    uint64_t begin=physical,end=begin+MAX(size,1u),page=begin&TARGET_PAGE_MASK,limit=page+TARGET_PAGE_SIZE;
    unsigned permissions=*access;bool partial=false;
    for(LqTcgHostMapping *at=map->regions;at;at=at->next) {
        uint64_t last=(uint64_t)at->base+at->size;
        if(at->base<limit && last>page && (at->base>page || last<limit))partial=true;
        if(at->base<end && last>begin) {
            if(!(at->access&needed))return false;
            permissions&=at->access|~7u;
        }
    }
    *access=permissions;if(partial)*page_size=1;return true;
}
static LqTcgHostMapping *find(LqTcgHostMap *map,uint64_t address)
{
    for(LqTcgHostMapping *at=map->regions;at;at=at->next)
        if(address>=at->base && address<(uint64_t)at->base+at->size)return at;
    return NULL;
}
static bool direct_range(LqTcgHostMap *map,uint32_t address,size_t length)
{
    uint64_t at=address,end=at+length;
    while(at<end){LqTcgHostMapping *region=find(map,at);if(!region || !region->host)return false;at=MIN(end,(uint64_t)region->base+region->size);}
    return true;
}
int lq_tcg_host_map_debug(LqTcgHostMap *map,uint32_t address,void *buffer,size_t length,bool write)
{
    if(!owner(map) || !map->registered || (!buffer && length) || (uint64_t)length>(UINT64_C(1)<<32)-address)return -EINVAL;
    if(!direct_range(map,address,length))return -ENXIO;
    if(!length)return 0;
    uint8_t *staging=g_try_malloc(length);if(!staging)return -ENOMEM;
    if(write)memcpy(staging,buffer,length);
    uint64_t at=address,end=at+length;uint8_t *bytes=staging;
    while(at<end) {
        LqTcgHostMapping *region=find(map,at);size_t chunk=MIN(end-at,(uint64_t)region->base+region->size-at);
        uint8_t *host=(uint8_t *)region->host+at-region->base;
        if(write)memcpy(host,bytes,chunk);else memcpy(bytes,host,chunk);
        bytes+=chunk;at+=chunk;
    }
    if(write)tb_flush(map->io->cpu);else memcpy(buffer,staging,length);
    g_free(staging);return 0;
}
int lq_tcg_host_map_invalidate(LqTcgHostMap *map,uint32_t address,size_t length)
{
    if(!owner(map) || !map->registered || (uint64_t)length>(UINT64_C(1)<<32)-address)return -EINVAL;
    if(!direct_range(map,address,length))return -ENXIO;
    if(length)tb_flush(map->io->cpu);
    return 0;
}
