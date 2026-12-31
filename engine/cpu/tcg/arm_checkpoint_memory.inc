#include "exec/ram_addr.h"
/* Appended to arm_map.c; private mapping metadata remains in its owner unit.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "arm_checkpoint.h"
typedef struct CheckpointMemoryRegion {
    LqTcgArmMapping *region;
    void *host;
    uint8_t *copy;
    uint32_t base,size;
    unsigned access;
} CheckpointMemoryRegion;
struct LqTcgArmCheckpointMemory {
    LqTcgArmMap *map;
    size_t count;
    CheckpointMemoryRegion regions[];
};

void lq_tcg_arm_checkpoint_memory_free(LqTcgArmCheckpointMemory **slot)
{
    if(!slot || !*slot)return;
    LqTcgArmCheckpointMemory *s=*slot;
    for(size_t i=0;i<s->count;++i)g_free(s->regions[i].copy);
    g_free(s);*slot=NULL;
}
int lq_tcg_arm_checkpoint_memory_capture(LqTcgHostIo *io,size_t limit,LqTcgArmCheckpointMemory **out)
{
    if(!io || !out || !limit)return -EINVAL;
    LqTcgArmMap *map=owner_maps;while(map && map->io!=io)map=map->next;
    if(!map || !owner(map) || !map->registered)return -EINVAL;
    size_t count=0,total=0;
    for(LqTcgArmMapping *r=map->regions;r;r=r->next){
        if(++count>1024)return -E2BIG;
        if(memory_region_is_ram(&r->mr) && (r->access&LQ_ACCESS_WRITE)){
            if(r->size>limit-total)return -ENOSPC;
            total+=r->size;
        }
    }
    LqTcgArmCheckpointMemory *s=g_try_malloc0(sizeof(*s)+count*sizeof(s->regions[0]));
    if(!s)return -ENOMEM;s->map=map;s->count=count;
    size_t i=0;
    for(LqTcgArmMapping *r=map->regions;r;r=r->next,++i){
        CheckpointMemoryRegion *v=&s->regions[i];
        v->region=r;v->base=r->base;v->size=r->size;v->access=r->access;
        v->host=memory_region_is_ram(&r->mr)?memory_region_get_ram_ptr(&r->mr):NULL;
        if(v->host && (v->access&LQ_ACCESS_WRITE)){
            v->copy=g_try_malloc(v->size);
            if(!v->copy){lq_tcg_arm_checkpoint_memory_free(&s);return -ENOMEM;}
            memcpy(v->copy,v->host,v->size);
        }
    }
    *out=s;return 0;
}
int lq_tcg_arm_checkpoint_memory_check(const LqTcgArmCheckpointMemory *s)
{
    if(!s || !owner(s->map) || !s->map->registered)return -EINVAL;
    LqTcgArmMapping *r=s->map->regions;
    for(size_t i=0;i<s->count;++i){
        const CheckpointMemoryRegion *v=&s->regions[i];
        if(!r || r!=v->region || r->base!=v->base || r->size!=v->size || r->access!=v->access)return -EXDEV;
        void *host=memory_region_is_ram(&r->mr)?memory_region_get_ram_ptr(&r->mr):NULL;
        if(host!=v->host)return -EXDEV;r=r->next;
    }
    return r?-EXDEV:0;
}
void lq_tcg_arm_checkpoint_memory_commit(const LqTcgArmCheckpointMemory *s)
{
    g_assert(!lq_tcg_arm_checkpoint_memory_check(s));
    for(size_t i=0;i<s->count;++i){
        const CheckpointMemoryRegion *v=&s->regions[i];
        if(v->copy)memcpy(v->host,v->copy,v->size);
    }
    /* Restore every translated backing alias that overlaps copied bytes.
     * Guest physical addresses are NOT TCG's RAMBlock addresses. Read-only
     * executable aliases have no copy of their own and must be included. */
    for(size_t i=0;i<s->count;++i){
        const CheckpointMemoryRegion *view=&s->regions[i];if(!view->host)continue;
        bool restored=false;const uintptr_t a=(uintptr_t)view->host;
        for(size_t j=0;j<s->count && !restored;++j){
            const CheckpointMemoryRegion *copy=&s->regions[j];if(!copy->copy)continue;
            const uintptr_t b=(uintptr_t)copy->host;
            restored=a>=b?a-b<copy->size:b-a<view->size;
        }
        if(restored){
            const ram_addr_t backing=memory_region_get_ram_addr(&view->region->mr);
            /* The TCG's existing code-dirty bit is clear for pages with
             * protected translated code. The ordinary not-dirty store path
             * uses this same predicate before invalidating a code page.
             * Keep every host alias; do not infer code identity from guest VA. */
            if(!cpu_physical_memory_all_dirty(backing,view->size,DIRTY_MEMORY_CODE)){
                const ram_addr_t end=backing+view->size;
                for(ram_addr_t page=backing;page<end;page+=TARGET_PAGE_SIZE)
                    if(!cpu_physical_memory_get_dirty_flag(page,DIRTY_MEMORY_CODE))
                        tb_invalidate_phys_range(page,MIN(page+TARGET_PAGE_SIZE,end)-1);
            }
        }
    }
    /* CPU restore still flushes the TLB and rebuilds architectural flags.
     * Public load retains its global TB flush; checkpoint rollback uses the
     * prevalidated selective invalidations above. */
}
int lq_tcg_arm_checkpoint_code16(const LqTcgArmCheckpointMemory *s,uint32_t pc,uint16_t *out)
{
    if(!out || (pc&1))return -EINVAL;
    int status=lq_tcg_arm_checkpoint_memory_check(s);if(status)return status;
    const uint8_t *code=NULL;
    for(size_t i=0;i<s->count;++i){const CheckpointMemoryRegion *v=&s->regions[i];
        if(v->host && v->size>=2 && pc>=v->base && pc-v->base<=v->size-2 &&
           (v->access&(LQ_ACCESS_READ|LQ_ACCESS_WRITE|LQ_ACCESS_EXEC))==(LQ_ACCESS_READ|LQ_ACCESS_EXEC))
            code=(const uint8_t*)v->host+(pc-v->base);
    }
    if(!code)return -ENOTSUP;
    const uintptr_t first=(uintptr_t)code;
    for(size_t i=0;i<s->count;++i){const CheckpointMemoryRegion *v=&s->regions[i];
        if(!v->host || !(v->access&LQ_ACCESS_WRITE))continue;
        const uintptr_t base=(uintptr_t)v->host;
        if(first>=base?first-base<v->size:base-first<2)return -ENOTSUP;
    }
    *out=(uint16_t)(code[0]|((unsigned)code[1]<<8));return 0;
}
bool lq_tcg_arm_checkpoint_direct_memory(const LqTcgArmCheckpointMemory *s,uint64_t address,unsigned size)
{
    if(!s || !size)return false;
    for(size_t i=0;i<s->count;++i){const CheckpointMemoryRegion *v=&s->regions[i];
        if(v->host && size<=v->size && address>=v->base && address-v->base<=v->size-size)return true;
    }
    return false;
}
