/* Appended after live_memory.inc in map owner.
 * SPDX-License-Identifier: GPL-3.0-or-later */
int lq_live_ingress_revision(CPUState *,uint64_t,uint64_t *);
int lq_live_ingress_write(CPUState *,uint32_t,const void *,uint32_t,uint64_t,uint64_t *);
int lq_live_ingress_revision(CPUState *cpu,uint64_t expected,uint64_t *next)
{
    int rc=lq_live_memory_ready(cpu,expected);if(rc)return rc;
    if(live_memory.checkpoint || live_memory.journal->copied_pages)return -EBUSY;
    if(expected==UINT64_MAX)return -EOVERFLOW;
    *next=++live_memory.revision;return 0;
}
int lq_live_ingress_write(CPUState *cpu,uint32_t address,const void *data,uint32_t size,uint64_t expected,uint64_t *next)
{
    int rc=lq_live_memory_ready(cpu,expected);if(rc)return rc;
    if(!data || !size || size>65536 || (uint64_t)address+size>UINT64_C(0x100000000))return -EINVAL;
    if(live_memory.checkpoint || live_memory.journal->copied_pages)return -EBUSY;
    if(expected==UINT64_MAX)return -EOVERFLOW;
    const LqTcgArmCheckpointMemory *s=live_memory.journal;uintptr_t host=0;
    for(size_t i=0;i<s->count;++i){const CheckpointMemoryRegion *r=&s->regions[i];
        if(r->host && (r->access&LQ_ACCESS_WRITE) && size<=r->size && address>=r->base && address-r->base<=r->size-size){host=(uintptr_t)r->host+address-r->base;break;}
    }
    if(!host)return -EACCES;
    // Copy before the first effect: a DMA source may alias its destination.
    uint8_t *copy=g_try_malloc(size);if(!copy)return -ENOMEM;memcpy(copy,data,size);
    memcpy((void*)host,copy,size);
#ifndef LQ_LIVE_INGRESS_SKIP_SYNC
    for(size_t i=0;i<live_memory.count;++i){const LiveTarget *t=&live_memory.targets[i];
        const uintptr_t first=MAX(host,t->private_host),last=MIN(host+size,t->private_host+t->size);
        if(first<last)memcpy((void*)(t->accepted_host+first-t->private_host),copy+first-host,last-first);
    }
#endif
    g_free(copy);
    // A code page may be executable through a different RAMBlock alias.
    for(size_t i=0;i<s->count;++i){const CheckpointMemoryRegion *r=&s->regions[i];if(!r->host)continue;
        const uintptr_t first=MAX(host,(uintptr_t)r->host),last=MIN(host+size,(uintptr_t)r->host+r->size);
        if(first>=last)continue;
        ram_addr_t a=r->ram+first-(uintptr_t)r->host,b=r->ram+last-(uintptr_t)r->host;
        tb_invalidate_phys_range(a,b-1);
    }
    *next=++live_memory.revision;return 0;
}
