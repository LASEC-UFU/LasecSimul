/* Appended to map after journal: first prototype copies all mapped backing.
 * Exhaustive origin bytes deliberately detect raw alias/code changes too.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "retained_memory.h"
#ifndef LQ_RETAIN_SKIP_BYTES
#define LQ_RETAIN_SKIP_BYTES 0
#endif
typedef struct RetainedRegion {
    LqTcgArmMapping *region;
    void *host;
    ram_addr_t ram;
    uint32_t base,size;
    unsigned access;
    uint8_t *origin,*future;
} RetainedRegion;
struct LqRetainedMemory {LqTcgArmMap *map;size_t count;RetainedRegion regions[];};
void lq_retained_memory_free(LqRetainedMemory **slot)
{
    if(!slot || !*slot)return;LqRetainedMemory *s=*slot;
    for(size_t i=0;i<s->count;++i){g_free(s->regions[i].origin);g_free(s->regions[i].future);}
    g_free(s);*slot=NULL;
}
int lq_retained_memory_capture(LqTcgArmCheckpointMemory *memory,LqRetainedMemory **out)
{
    int rc=lq_tcg_arm_checkpoint_memory_check(memory);if(rc)return rc;
    LqRetainedMemory *s=g_try_malloc0(sizeof(*s)+memory->count*sizeof(s->regions[0]));if(!s)return -ENOMEM;
    s->map=memory->map;s->count=memory->count;size_t total=0;
    for(size_t i=0;i<s->count;++i){const CheckpointMemoryRegion *old=&memory->regions[i];RetainedRegion *r=&s->regions[i];
        *r=(RetainedRegion){.region=old->region,.host=old->host,.ram=old->ram,.base=old->base,.size=old->size,.access=old->access};
        if(!r->host)continue;
        if(r->size>16*1024*1024-total){lq_retained_memory_free(&s);return -ENOSPC;}total+=r->size;
        r->origin=g_try_malloc(r->size);r->future=g_try_malloc(r->size);
        if(!r->origin || !r->future){lq_retained_memory_free(&s);return -ENOMEM;}
        memcpy(r->future,r->host,r->size);
    }
    *out=s;return 0;
}
void lq_retained_memory_origin(LqRetainedMemory *s)
{for(size_t i=0;i<s->count;++i)if(s->regions[i].host)memcpy(s->regions[i].origin,s->regions[i].host,s->regions[i].size);}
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
        if(r->host && (r->access&LQ_ACCESS_WRITE))memcpy(r->host,r->future,r->size);
    }
    /* Conservative for this new forward application; includes all code
     * aliases. Selective journal invalidation is a later measured change. */
    tb_flush(s->map->io->cpu);
}
