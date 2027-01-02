/* Included only by host_io.c. State is per instance, TLS is a borrowed run scope.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "exec/cpu-common.h"
static uint64_t lq_admission_generation;
static __thread LqTcgIoAdmissionScope *lq_admission_scope;

int lq_tcg_io_admission_init(LqCpuIoAdmissionState *state)
{
    if(!state)return -EINVAL;
    uint64_t old=qatomic_read(&lq_admission_generation);
    for(;;){
        if(old==UINT64_MAX)return -ERANGE;
        uint64_t seen=qatomic_cmpxchg(&lq_admission_generation,old,old+1);
        if(seen==old)break;
        old=seen;
    }
    *state=(LqCpuIoAdmissionState){.generation=old+1};return 0;
}
int lq_tcg_io_admission_configure(LqCpuIoAdmissionState *state,const LqCpuIoAdmissionConfig *config,LqCpuIoAdmissionState *out)
{
    if(!state || !config || !out || config->reserved || config->enabled>1)return -EINVAL;
    if(!state->generation || config->generation!=state->generation)return -EINVAL;
    if(config->revision!=state->revision)return -EAGAIN;
    if(state->revision==UINT64_MAX)return -ERANGE;
    LqCpuIoAdmissionState next=*state;
    ++next.revision;next.allowed_cycle=config->allowed_cycle;next.write_allowed_cycle=config->write_allowed_cycle;
    next.flags=config->enabled?LQ_CPU_IO_ADMISSION_ENABLED:0;
    next.cycle=0;next.address=next.size=next.write=0;next.error=0;
    *state=next;*out=next;return 0;
}
int lq_tcg_io_admission_enter(LqTcgIoAdmissionScope *scope,LqTcgHostIo *io,LqCpuIoAdmissionState *state)
{
    if(!scope || !io || !state || !state->generation || lq_admission_scope ||
       current_cpu!=io->cpu || !qemu_cpu_is_self(io->cpu) || bql_locked() || io->active || io->cpu->running)return -EBUSY;
    *scope=(LqTcgIoAdmissionScope){io,state};lq_admission_scope=scope;
    state->flags&=~LQ_CPU_IO_ADMISSION_DEFERRED;
    state->cycle=0;state->address=state->size=state->write=0;state->error=0;
    return 0;
}
void lq_tcg_io_admission_leave(LqTcgIoAdmissionScope *scope)
{
    g_assert(scope && lq_admission_scope==scope && !scope->io->active && !bql_locked());
    lq_admission_scope=NULL;
}
bool lq_tcg_io_admission_accepts(LqTcgHostRegion *region,hwaddr offset,unsigned size,unsigned access)
{
    LqTcgIoAdmissionScope *scope=lq_admission_scope;
    if(!scope || scope->io!=region->io)return true;
    LqCpuIoAdmissionState *state=scope->state;
    LqTcgHostIo *io=region->io;CPUState *cpu=io->cpu;
    uint64_t remaining=cpu->neg.icount_decr.u16.low+(uint64_t)cpu->icount_extra;
    if(io->retracted>io->granted || remaining>=io->granted-io->retracted){state->error=-ERANGE;return false;}
    uint64_t cycle=io->cycles+io->granted-io->retracted-remaining-1;
    const uint64_t allowed=access==LQ_ACCESS_WRITE?state->write_allowed_cycle:state->allowed_cycle;
    if(cycle<=allowed)return true;
    if(!cpu->mem_io_pc){state->error=-ENOTSUP;return false;}
    if(state->deferrals!=UINT64_MAX)++state->deferrals;
    state->cycle=cycle;state->address=region->base+offset;state->size=size;
    state->write=access==LQ_ACCESS_WRITE;state->flags|=LQ_CPU_IO_ADMISSION_DEFERRED;
    cpu->exception_index=EXCP_INTERRUPT;
    cpu_loop_exit_restore(cpu,cpu->mem_io_pc);
}
