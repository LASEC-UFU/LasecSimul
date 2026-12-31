/* Experimental first-write journal in the actual native mapping owner.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "exec/ram_addr.h"
#include "arm_checkpoint.h"
#include "checkpoint_journal.h"
#ifndef LQ_JOURNAL_COMPARE
#define LQ_JOURNAL_COMPARE 0
#endif
typedef struct CheckpointMemoryRegion {
    LqTcgArmMapping *region;
    void *host;
    ram_addr_t ram;
    uint32_t base,size;
    unsigned access;
} CheckpointMemoryRegion;
typedef struct JournalSpan {
    uintptr_t host;
    size_t size,offset,first,count;
} JournalSpan;
struct LqTcgArmCheckpointMemory {
    LqTcgArmMap *map;
    size_t count,spans,pages,bytes,copied_pages,copied_bytes;
    JournalSpan *span;
    uint8_t *saved,*storage,*oracle;
    bool armed;
    CheckpointMemoryRegion regions[];
};
static int journal_span_order(const void *left,const void *right)
{
    uintptr_t a=((const JournalSpan*)left)->host,b=((const JournalSpan*)right)->host;
    return a<b?-1:a>b;
}
void lq_tcg_arm_checkpoint_memory_free(LqTcgArmCheckpointMemory **slot)
{
    if(!slot || !*slot)return;
    LqTcgArmCheckpointMemory *s=*slot;
#if LQ_JOURNAL_COMPARE
    static __thread bool reported;
    if(s->armed && !reported){
        fprintf(stderr,"checkpointJournal=pages:%zu/%zu,bytes:%zu/%zu,aliases-deduplicated,oracle=full\n",
            s->copied_pages,s->pages,s->copied_bytes,s->bytes);reported=true;
    }
#endif
    g_free(s->span);g_free(s->saved);g_free(s->storage);g_free(s->oracle);g_free(s);*slot=NULL;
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
            if(r->size>limit-total)return -ENOSPC;total+=r->size;
        }
    }
    LqTcgArmCheckpointMemory *s=g_try_malloc0(sizeof(*s)+count*sizeof(s->regions[0]));
    if(!s)return -ENOMEM;s->map=map;s->count=count;
    s->span=g_try_new0(JournalSpan,count?count:1);
    if(!s->span){lq_tcg_arm_checkpoint_memory_free(&s);return -ENOMEM;}
    size_t i=0;
    for(LqTcgArmMapping *r=map->regions;r;r=r->next,++i){
        CheckpointMemoryRegion *v=&s->regions[i];
        v->region=r;v->base=r->base;v->size=r->size;v->access=r->access;
        if(memory_region_is_ram(&r->mr)){
            v->host=memory_region_get_ram_ptr(&r->mr);v->ram=memory_region_get_ram_addr(&r->mr);
            if((uintptr_t)v->host>UINTPTR_MAX-v->size){lq_tcg_arm_checkpoint_memory_free(&s);return -EOVERFLOW;}
            if(v->access&LQ_ACCESS_WRITE)s->span[s->spans++]=(JournalSpan){.host=(uintptr_t)v->host,.size=v->size};
        }
    }
    /* Canonical host intervals, not guest VA or per-alias RAMBlock IDs.
     * Never read a byte outside the union of declared writable buffers. */
    qsort(s->span,s->spans,sizeof(*s->span),journal_span_order);
    size_t merged=0;
    for(i=0;i<s->spans;++i){
        JournalSpan v=s->span[i];
        if(merged && v.host-s->span[merged-1].host<=s->span[merged-1].size){
            JournalSpan *last=&s->span[merged-1];last->size=MAX(last->size,v.host-last->host+v.size);
        }else s->span[merged++]=v;
    }
    s->spans=merged;
    for(i=0;i<s->spans;++i){
        JournalSpan *v=&s->span[i];v->offset=s->bytes;v->first=s->pages;
        v->count=(v->size+TARGET_PAGE_SIZE-1)/TARGET_PAGE_SIZE;
        s->pages+=v->count;s->bytes+=v->size;
    }
    g_assert(s->bytes<=total && total<=limit);
    /* Reserve the maximum backup storage before activation. A write hook
     * never allocates and cannot leave an instruction half saved on OOM. */
    s->saved=g_try_malloc0(MAX(s->pages,1));s->storage=g_try_malloc(MAX(s->bytes,1));
#if LQ_JOURNAL_COMPARE
    s->oracle=g_try_malloc(MAX(s->bytes,1));
#endif
    if(!s->saved || !s->storage || (LQ_JOURNAL_COMPARE && !s->oracle)){
        lq_tcg_arm_checkpoint_memory_free(&s);return -ENOMEM;
    }
#if LQ_JOURNAL_COMPARE
    for(i=0;i<s->spans;++i)memcpy(s->oracle+s->span[i].offset,(void*)s->span[i].host,s->span[i].size);
#endif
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
        if(host!=v->host || (host && memory_region_get_ram_addr(&r->mr)!=v->ram))return -EXDEV;r=r->next;
    }
    if(r)return -EXDEV;
#if LQ_JOURNAL_COMPARE
    for(size_t i=0;i<s->spans;++i){const JournalSpan *v=&s->span[i];
        for(size_t page=0;page<v->count;++page){
            size_t at=page*TARGET_PAGE_SIZE,len=MIN(TARGET_PAGE_SIZE,v->size-at);
            const void *actual=s->saved[v->first+page]?s->storage+v->offset+at:(void*)(v->host+at);
            if(memcmp(actual,s->oracle+v->offset+at,len)){
                fprintf(stderr,"Checkpoint journal differs from complete RAM oracle\n");return -EPROTO;
            }
        }
    }
#endif
    return 0;
}
static int journal_touch_host(LqTcgArmCheckpointMemory *s,uintptr_t host,size_t size)
{
    if(!size || host>UINTPTR_MAX-size)return -EINVAL;
    for(size_t i=0;i<s->spans;++i){JournalSpan *v=&s->span[i];
        if(host<v->host || host-v->host>v->size || size>v->size-(host-v->host))continue;
        size_t first=(host-v->host)/TARGET_PAGE_SIZE,last=(host-v->host+size-1)/TARGET_PAGE_SIZE;
        for(size_t page=first;page<=last;++page)if(!s->saved[v->first+page]){
            size_t at=page*TARGET_PAGE_SIZE,len=MIN(TARGET_PAGE_SIZE,v->size-at);
            memcpy(s->storage+v->offset+at,(void*)(v->host+at),len);
            s->saved[v->first+page]=1;++s->copied_pages;s->copied_bytes+=len;
        }
        return 0;
    }
    return -EXDEV;
}
void lq_checkpoint_journal_arm(LqTcgArmCheckpointMemory *s)
{
    /* This operation follows every fallible begin operation. New TLB fills
     * also take the not-dirty route while the checkpoint is active. The
     * existing bitmap clients are never cleared or borrowed by this journal. */
#ifdef LQ_JOURNAL_ACTIVE_TLB
    lq_checkpoint_journal_rearm(s->map->io->cpu);
#else
    for(size_t i=0;i<s->spans;++i)
        tlb_reset_dirty(s->map->io->cpu,s->span[i].host,s->span[i].size);
#endif
    s->armed=true;
}
int lq_checkpoint_journal_ram(LqTcgArmCheckpointMemory *s,uint64_t ram,unsigned size)
{
    if(!s || !size)return -EINVAL;
    for(size_t i=0;i<s->count;++i){const CheckpointMemoryRegion *v=&s->regions[i];
        if(!v->host || !(v->access&LQ_ACCESS_WRITE) || ram<v->ram || ram-v->ram>=v->size)continue;
        size_t at=ram-v->ram;if(size>v->size-at)return -EXDEV;
        /* A successful not-dirty callback can clear the whole TLB page.
         * Save all of that page before allowing any store to bypass us. */
        size_t first=at&TARGET_PAGE_MASK,last=MIN((at+size+TARGET_PAGE_SIZE-1)&TARGET_PAGE_MASK,v->size);
        return journal_touch_host(s,(uintptr_t)v->host+first,last-first);
    }
    return -EXDEV;
}
int lq_checkpoint_journal_helper(LqTcgArmCheckpointMemory *s,uint64_t address,unsigned size)
{
    for(size_t i=0;i<s->count;++i){const CheckpointMemoryRegion *v=&s->regions[i];
        if(!v->host || address<v->base || address-v->base>v->size || size>v->size-(address-v->base))continue;
        /* The existing helper barrier does not label reads versus writes.
         * Conservatively save writable backing for either kind of access. */
        return v->access&LQ_ACCESS_WRITE?journal_touch_host(s,(uintptr_t)v->host+address-v->base,size):0;
    }
    return -EXDEV;
}
void lq_tcg_arm_checkpoint_memory_commit(const LqTcgArmCheckpointMemory *s)
{
    g_assert(!lq_tcg_arm_checkpoint_memory_check(s));
    for(size_t i=0;i<s->spans;++i){const JournalSpan *v=&s->span[i];
        for(size_t page=0;page<v->count;++page)if(s->saved[v->first+page]){
            size_t at=page*TARGET_PAGE_SIZE,len=MIN(TARGET_PAGE_SIZE,v->size-at);
            memcpy((void*)(v->host+at),s->storage+v->offset+at,len);
        }
    }
    /* Include every RAMBlock alias of each restored canonical span. */
    for(size_t i=0;i<s->count;++i){const CheckpointMemoryRegion *view=&s->regions[i];if(!view->host)continue;
        const uintptr_t start=(uintptr_t)view->host,end=start+view->size;
        for(size_t j=0;j<s->spans;++j){const JournalSpan *v=&s->span[j];
            for(size_t page=0;page<v->count;++page)if(s->saved[v->first+page]){
                size_t at=page*TARGET_PAGE_SIZE,len=MIN(TARGET_PAGE_SIZE,v->size-at);
                uintptr_t a=MAX(start,v->host+at),b=MIN(end,v->host+at+len);
                if(a>=b)continue;
                ram_addr_t first=view->ram+(a-start),last=view->ram+(b-start);
                for(ram_addr_t p=first&TARGET_PAGE_MASK;p<last;p+=TARGET_PAGE_SIZE)
                    if(!cpu_physical_memory_get_dirty_flag(p,DIRTY_MEMORY_CODE))
                        tb_invalidate_phys_range(MAX(p,first),MIN(p+TARGET_PAGE_SIZE,last)-1);
            }
        }
    }
#if LQ_JOURNAL_COMPARE
    for(size_t i=0;i<s->spans;++i)g_assert(!memcmp((void*)s->span[i].host,s->oracle+s->span[i].offset,s->span[i].size));
#endif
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
    for(size_t i=0;i<s->spans;++i){const JournalSpan *v=&s->span[i];
        if(first>=v->host?first-v->host<v->size:v->host-first<2)return -ENOTSUP;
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
