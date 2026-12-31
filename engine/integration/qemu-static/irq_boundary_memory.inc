/* Instruction fetch from the transaction's already validated immutable ROM.
 * No public active-CPU snapshot or general active map access is introduced.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "irq_boundary.h"
int lq_test_checkpoint_active_code16(CPUState *cpu,const LqTcgArmCheckpointMemory *s,uint32_t pc,uint16_t *out)
{
    if(!out || (pc&1) || !s || s!=live_memory.journal || !live_memory.checkpoint ||
       !lq_live_memory_bound(cpu) || !s->map->registered || current_cpu!=cpu ||
       !qemu_cpu_is_self(cpu) || !bql_locked() || !s->map->io->active)return -EINVAL;
    const uint8_t *code=NULL;
    for(size_t i=0;i<s->count;++i){const CheckpointMemoryRegion *v=&s->regions[i];
        if(v->host && v->size>=2 && pc>=v->base && pc-v->base<=v->size-2 &&
           (v->access&7)==(LQ_ACCESS_READ|LQ_ACCESS_EXEC))code=(const uint8_t*)v->host+(pc-v->base);
    }
    if(!code)return -ENOTSUP;
    const uintptr_t first=(uintptr_t)code;
    for(size_t i=0;i<s->spans;++i){const JournalSpan *v=&s->span[i];
        if(first>=v->host?first-v->host<v->size:v->host-first<2)return -ENOTSUP;
    }
    *out=(uint16_t)(code[0]|((unsigned)code[1]<<8));return 0;
}
