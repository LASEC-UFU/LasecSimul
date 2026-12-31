/* Appended inside the map owner after the journal. Accepted targets never
 * overlap private TCG buffers. Copies are limited to touched backing pages.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "live_memory.h"
#ifndef LQ_LIVE_SKIP_PUBLISH
#define LQ_LIVE_SKIP_PUBLISH 0
#endif
#ifndef LQ_LIVE_PERSISTENT_TRACKING
#define LQ_LIVE_PERSISTENT_TRACKING 0
#endif
typedef struct LiveTarget {uintptr_t private_host,accepted_host;size_t size;} LiveTarget;
typedef struct LiveMemory {
    LqTcgArmCheckpointMemory *journal;
    LiveTarget *targets;
    size_t count;
    uint64_t revision,bytes,publications;
    bool checkpoint,publish_on_free,armed;
} LiveMemory;
static __thread LiveMemory live_memory;
static bool live_overlap(uintptr_t a,size_t an,uintptr_t b,size_t bn)
{return a<=b?b-a<an:a-b<bn;}
bool lq_live_memory_bound(CPUState *cpu)
{return live_memory.journal && live_memory.journal->map->io->cpu==cpu;}
static void live_reset(void)
{
    LqTcgArmCheckpointMemory *s=live_memory.journal;
    memset(s->saved,0,s->pages);s->copied_pages=s->copied_bytes=0;
    if(!LQ_LIVE_PERSISTENT_TRACKING || !live_memory.armed)lq_checkpoint_journal_arm(s);
    live_memory.armed=true;
}
int lq_live_memory_ready(CPUState *cpu,uint64_t revision)
{
    if(!lq_live_memory_bound(cpu))return -ENOTSUP;
    if(live_memory.revision!=revision)return -EXDEV;
    return lq_tcg_arm_checkpoint_memory_check(live_memory.journal);
}
int lq_live_memory_bind(LqTcgHostIo *io,const LqLiveBinding *bindings,uint32_t count,uint64_t revision)
{
    if(!io || !bindings || !count || count>1024 || !revision || live_memory.journal)return -EINVAL;
    LqTcgArmCheckpointMemory *s=NULL;int status=live_journal_capture_new(io,16*1024*1024,&s);if(status)return status;
    LiveTarget *targets=g_try_new0(LiveTarget,count);if(!targets){live_journal_free_real(&s);return -ENOMEM;}
    size_t hosts=0;
    for(size_t i=0;i<s->count && !status;++i){const CheckpointMemoryRegion *r=&s->regions[i];if(!r->host)continue;
        if(hosts==count){status=-EINVAL;break;}
        const LqLiveBinding *b=NULL;LiveTarget *t=&targets[hosts++];
        for(uint32_t j=0;j<count;++j)if(bindings[j].base==r->base){if(b){status=-EINVAL;break;}b=&bindings[j];}
        if(status || !b){status=-EINVAL;break;}
        if(b->base!=r->base || b->size!=r->size || b->access!=r->access || b->reserved || !b->accepted ||
           (uintptr_t)b->accepted>UINTPTR_MAX-b->size){status=-EINVAL;break;}
        *t=(LiveTarget){(uintptr_t)r->host,(uintptr_t)b->accepted,r->size};
    }
    if(hosts!=count)status=-EINVAL;
    // Initial full comparison occurs only at binding, never per future block.
    for(size_t i=0;i<count && !status;++i){const LiveTarget *a=&targets[i];
        for(size_t j=0;j<count;++j){const LiveTarget *b=&targets[j];
            if(live_overlap(a->private_host,a->size,b->accepted_host,b->size)){status=-EINVAL;break;}
            const bool p=live_overlap(a->private_host,a->size,b->private_host,b->size);
            const bool c=live_overlap(a->accepted_host,a->size,b->accepted_host,b->size);
            if(p!=c || (p && (a->private_host<=b->private_host?
               b->private_host-a->private_host!=b->accepted_host-a->accepted_host:
               a->private_host-b->private_host!=a->accepted_host-b->accepted_host))){status=-EINVAL;break;}
        }
        if(!status && memcmp((void*)a->private_host,(void*)a->accepted_host,a->size))status=-EXDEV;
    }
    if(status){g_free(targets);live_journal_free_real(&s);return status;}
    live_memory=(LiveMemory){.journal=s,.targets=targets,.count=count,.revision=revision};live_reset();return 0;
}
void lq_live_memory_publish(CPUState *cpu)
{
    if(!lq_live_memory_bound(cpu) || live_memory.checkpoint)return;
    LqTcgArmCheckpointMemory *s=live_memory.journal;
    if(!s->copied_pages)return;
    for(size_t i=0;i<s->spans;++i){const JournalSpan *span=&s->span[i];
        for(size_t page=0;page<span->count;++page)if(s->saved[span->first+page]){
            const uintptr_t first=span->host+page*TARGET_PAGE_SIZE;
            const uintptr_t last=first+MIN(TARGET_PAGE_SIZE,span->size-page*TARGET_PAGE_SIZE);
            for(size_t j=0;j<live_memory.count;++j){const LiveTarget *t=&live_memory.targets[j];
                const uintptr_t a=MAX(first,t->private_host),b=MIN(last,t->private_host+t->size);
                if(a>=b)continue;
                if(!LQ_LIVE_SKIP_PUBLISH)memcpy((void*)(t->accepted_host+a-t->private_host),(void*)a,b-a);
                live_memory.bytes+=b-a;
            }
        }
    }
    ++live_memory.publications;live_reset();
}
void lq_live_memory_resolving(CPUState *cpu,bool commit)
{if(lq_live_memory_bound(cpu))live_memory.publish_on_free=commit;}
int lq_tcg_arm_checkpoint_memory_capture(LqTcgHostIo *io,size_t limit,LqTcgArmCheckpointMemory **out)
{
    LqTcgArmCheckpointMemory *s=live_memory.journal;
    if(!s || s->map->io!=io)return live_journal_capture_new(io,limit,out);
    if(live_memory.checkpoint || s->copied_pages)return -EBUSY;
    if(s->bytes>limit)return -ENOSPC;
    int status=lq_tcg_arm_checkpoint_memory_check(s);if(status)return status;
    live_memory.checkpoint=true;live_memory.publish_on_free=false;*out=s;return 0;
}
void lq_tcg_arm_checkpoint_memory_free(LqTcgArmCheckpointMemory **slot)
{
    if(!slot || !*slot)return;
    if(*slot!=live_memory.journal){live_journal_free_real(slot);return;}
    bool publish=live_memory.publish_on_free;live_memory.checkpoint=live_memory.publish_on_free=false;*slot=NULL;
    if(publish)lq_live_memory_publish(live_memory.journal->map->io->cpu);
    else live_reset();
}
void lq_live_memory_before_store(CPUState *cpu,uint64_t ram,unsigned size,uintptr_t ra)
{
    if(!lq_live_memory_bound(cpu) || live_memory.checkpoint)return;
    // All registered writable private buffers are covered; failure refuses
    // the store before its effect instead of silently losing dirty tracking.
    int rc=lq_checkpoint_journal_ram(live_memory.journal,ram,size);g_assert(!rc);
}
void lq_live_memory_before_helper(CPUState *cpu,uint64_t address,unsigned size)
{
    if(!lq_live_memory_bound(cpu) || live_memory.checkpoint)return;
    if(lq_tcg_arm_checkpoint_direct_memory(live_memory.journal,address,size)){
        int rc=lq_checkpoint_journal_helper(live_memory.journal,address,size);g_assert(!rc);
    }
}
uint64_t lq_live_memory_bytes(CPUState *cpu)
{return lq_live_memory_bound(cpu)?live_memory.bytes:0;}
void lq_live_memory_release(CPUState *cpu)
{
    if(!lq_live_memory_bound(cpu))return;
    g_assert(!live_memory.checkpoint && !live_memory.journal->copied_pages);
    fprintf(stderr,"liveMemory=publications:%" PRIu64 ",bytes:%" PRIu64 ",private-separated,pool-released\n",live_memory.publications,live_memory.bytes);
    g_free(live_memory.targets);live_journal_free_real(&live_memory.journal);memset(&live_memory,0,sizeof(live_memory));
}
