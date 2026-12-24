/* Composed after native loop-trace.c; drop cached pointers into retired CPU
 * registers/backing after the owner retirement fence and TB flush.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "xtensa_retire.h"
#include "qemu/main-loop.h"
int lq_tcg_xtensa_retired_trace_free(CPUState *cpu)
{
    if(!cpu || !bql_locked())return -EINVAL;
    if(current_cpu || !lq_tcg_xtensa_owner_retired() || !lq_tcg_xtensa_core_owned(cpu) || cpu->running)return -EBUSY;
    if(cpu->cpu_index<0 || cpu->cpu_index>=G_N_ELEMENTS(traces))return -ENOTSUP;
    LoopTrace *trace=traces[cpu->cpu_index];
    if(cpu->loop_trace && cpu->loop_trace!=trace)return -ENOTSUP;
    cpu->loop_trace=NULL;cpu->tcg_cflags&=~CF_TRACE;traces[cpu->cpu_index]=NULL;
    unsigned freed=trace!=NULL;if(trace)qemu_vfree(trace);
    memset(heads,0,sizeof(heads));heads_count=0;
    printf("XTENSA TRACE freed=%u heads=0\n",freed);return 0;
}
