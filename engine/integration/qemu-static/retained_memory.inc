/* Appended to map after journal: first prototype copies all mapped backing.
 * Exhaustive origin bytes deliberately detect raw alias/code changes too.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "retained_memory.h"
#ifndef LQ_RETAIN_SKIP_BYTES
#define LQ_RETAIN_SKIP_BYTES 0
#endif
#ifndef LQ_RETAIN_SKIP_INVALIDATE
#define LQ_RETAIN_SKIP_INVALIDATE 0
#endif
typedef struct RetainedRegion {
    LqTcgArmMapping *region;
    void *host;
    ram_addr_t ram;
    uint32_t base,size;
    unsigned access;
    uint8_t *origin,*future,*changed;
} RetainedRegion;
struct LqRetainedMemory {LqTcgArmMap *map;size_t count;RetainedRegion regions[];};
void lq_retained_memory_free(LqRetainedMemory **slot)
{
    if(!slot || !*slot)return;LqRetainedMemory *s=*slot;
    for(size_t i=0;i<s->count;++i){g_free(s->regions[i].origin);g_free(s->regions[i].future);g_free(s->regions[i].changed);}
    g_free(s);*slot=NULL;
}
int lq_retained_memory_capture(LqTcgArmCheckpointMemory *memory,LqRetainedMemory **out)
{
    int rc=lq_tcg_arm_checkpoint_memory_check(memory);if(rc)return rc;
    LqRetainedMemory *s=*out;
    bool reuse=s && s->map==memory->map && s->count==memory->count;
    if(reuse)for(size_t i=0;i<s->count;++i){const CheckpointMemoryRegion *old=&memory->regions[i];const RetainedRegion *r=&s->regions[i];
        if(r->region!=old->region || r->host!=old->host || r->ram!=old->ram || r->base!=old->base || r->size!=old->size || r->access!=old->access){reuse=false;break;}
    }
    if(!reuse){lq_retained_memory_free(out);s=g_try_malloc0(sizeof(*s)+memory->count*sizeof(s->regions[0]));if(!s)return -ENOMEM;
        s->map=memory->map;s->count=memory->count;
    }
    size_t total=0;
    for(size_t i=0;i<s->count;++i){const CheckpointMemoryRegion *old=&memory->regions[i];RetainedRegion *r=&s->regions[i];
        if(!reuse)*r=(RetainedRegion){.region=old->region,.host=old->host,.ram=old->ram,.base=old->base,.size=old->size,.access=old->access};
        if(!r->host)continue;
        if(r->size>16*1024*1024-total){*out=NULL;lq_retained_memory_free(&s);return -ENOSPC;}total+=r->size;
        if(!reuse){r->origin=g_try_malloc(r->size);r->future=g_try_malloc(r->size);
            r->changed=g_try_malloc0((r->size+TARGET_PAGE_SIZE-1)/TARGET_PAGE_SIZE);
            if(!r->origin || !r->future || !r->changed){*out=NULL;lq_retained_memory_free(&s);return -ENOMEM;}
        }
        memcpy(r->future,r->host,r->size);
    }
    *out=s;return 0;
}
void lq_retained_memory_origin(LqRetainedMemory *s)
{
    for(size_t i=0;i<s->count;++i){RetainedRegion *r=&s->regions[i];if(!r->host)continue;
        memcpy(r->origin,r->host,r->size);
        if(r->access&LQ_ACCESS_WRITE)for(size_t at=0;at<r->size;at+=TARGET_PAGE_SIZE){
            const size_t length=MIN(TARGET_PAGE_SIZE,r->size-at);
            r->changed[at/TARGET_PAGE_SIZE]=memcmp(r->origin+at,r->future+at,length)!=0;
        }
    }
}
int lq_retained_memory_check(const LqRetainedMemory *s)
{
    if(!s || !owner(s->map) || !s->map->registered)return -EINVAL;
    LqTcgArmMapping *at=s->map->regions;
    for(size_t i=0;i<s->count;++i){const RetainedRegion *r=&s->regions[i];
        if(!at || at!=r->region || at->base!=r->base || at->size!=r->size || at->access!=r->access)return -EXDEV;
        void *host=memory_region_is_ram(&at->mr)?memory_region_get_ram_ptr(&at->mr):NULL;
        if(host!=r->host || (host && (memory_region_get_ram_addr(&at->mr)!=r->ram || (!LQ_RETAIN_SKIP_BYTES && memcmp(host,r->origin,r->size)))))return -EXDEV;
        at=at->next;
    }
    return at?-EXDEV:0;
}
void lq_retained_memory_apply(const LqRetainedMemory *s)
{
    for(size_t i=0;i<s->count;++i){const RetainedRegion *r=&s->regions[i];
        if(!r->host || !(r->access&LQ_ACCESS_WRITE))continue;
        for(size_t at=0;at<r->size;at+=TARGET_PAGE_SIZE)if(r->changed[at/TARGET_PAGE_SIZE])
            memcpy((uint8_t*)r->host+at,r->future+at,MIN(TARGET_PAGE_SIZE,r->size-at));
    }
    if(LQ_RETAIN_SKIP_INVALIDATE)return;
    // A writable backing can also be executable through a read-only alias.
    // Invalidate every RAMBlock view of a changed host span, using the same
    // inclusive physical ranges and code dirty flags as checkpoint rollback.
    for(size_t i=0;i<s->count;++i){const RetainedRegion *view=&s->regions[i];if(!view->host)continue;
        const uintptr_t start=(uintptr_t)view->host,end=start+view->size;
        for(size_t j=0;j<s->count;++j){const RetainedRegion *r=&s->regions[j];
            if(!r->host || !(r->access&LQ_ACCESS_WRITE))continue;
            for(size_t at=0;at<r->size;at+=TARGET_PAGE_SIZE)if(r->changed[at/TARGET_PAGE_SIZE]){
                const size_t length=MIN(TARGET_PAGE_SIZE,r->size-at);
                const uintptr_t a=MAX(start,(uintptr_t)r->host+at),b=MIN(end,(uintptr_t)r->host+at+length);
                if(a>=b)continue;
                ram_addr_t first=view->ram+(a-start),last=view->ram+(b-start);
                for(ram_addr_t p=first&TARGET_PAGE_MASK;p<last;p+=TARGET_PAGE_SIZE)
                    if(!cpu_physical_memory_get_dirty_flag(p,DIRTY_MEMORY_CODE))
                        tb_invalidate_phys_range(MAX(p,first),MIN(p+TARGET_PAGE_SIZE,last)-1);
            }
        }
    }
}
