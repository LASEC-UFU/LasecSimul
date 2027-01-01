/* One quiescent owner capture, sharing the public idle-query semantics.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "live_accepted_state.h"
int lq_test_accepted_snapshot(LqTcgArmInstance *,bool,LqAcceptedResponse *);
int lq_test_accepted_snapshot(LqTcgArmInstance *in,bool need_idle,LqAcceptedResponse *out)
{
    int rc=operation_begin(in);if(rc)return rc;
    CPUState *cpu=in->cpu;LqTcgClockSample sample;LqCpuIdleState idle={0};
    if(!lq_test_live_bound(in) || lq_test_live_pending(in))rc=-EBUSY;
    if(!rc && (first_cpu!=cpu || CPU_NEXT(cpu)))rc=-ENOTSUP;
    if(!rc && need_idle)rc=lq_tcg_clock_capture(cpu,&sample);
    if(!rc && need_idle && sample.mode!=LQ_TCG_CLOCK_RATIONAL)rc=-ENOTSUP;
    if(!rc && need_idle){
        idle.own=(LqCpuClockState){sample.own.now_ps,sample.own.period_num,sample.own.hz,sample.own.phase,in->config.clock_hz};
        idle.deadline_ps=LQ_TIME_NEVER;
        idle.sleeping=cpu->halted && !cpu->stop && !cpu->stopped && cpu_work_list_empty(cpu) &&
            !qatomic_read(&in->runner.exit_requested) && !cpu_has_work(cpu);
        const int64_t delta=qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL,QEMU_TIMER_ATTR_ALL);
        if(delta>=0){int64_t absolute,raw;
            if(__builtin_add_overflow(sample.reported_global_ns,delta,&absolute) ||
               __builtin_sub_overflow(absolute,sample.bias_ns,&raw) || raw<0 || raw>=LQ_TIME_NEVER/1000)rc=-ERANGE;
            else idle.deadline_ps=raw*1000;
        }
    }
    /* live bind certified the immutable M4F context and forbids remapping or
     * model replacement. CPUState is ARMCPU's first member; no repeated QOM
     * dynamic cast is needed for each accepted receipt. */
    _Static_assert(offsetof(ARMCPU,parent_obj)==0,"CPU embedding");
    if(!rc){out->idle=idle;out->pc=((ARMCPU*)cpu)->env.regs[15];out->pc_bits=32;out->cycles=in->io.cycles;
        out->valid=LQ_ACCEPTED_BASIC|(need_idle?LQ_ACCEPTED_IDLE_STATE:0);}
    bql_unlock();return rc;
}
