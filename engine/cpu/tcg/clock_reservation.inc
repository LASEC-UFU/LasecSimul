/* Appended after clock_restore.inc in the inventory-bound clock unit.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "clock_reservation.h"
#include "sysemu/cpus.h"

static struct {
    CPUState *cpu;
    uint64_t serial,token,rate_generation;
    LqTcgClockSample saved;
    double close_until_ns,global_mirror_ns;
    int64_t warp_start;
    unsigned prior_warp_depth;
    bool waiting;
    bool bounded;
    int64_t deadline_delta;
    LqClock limit;
} lq_clock_reservation;

static int reservation_context(CPUState *cpu)
{
    if(!cpu || current_cpu!=cpu || !qemu_cpu_is_self(cpu) || !bql_locked() ||
       qatomic_read(&cpu->running))return -EINVAL;
    if(icount_enabled()!=ICOUNT_PRECISE || replay_mode!=REPLAY_MODE_NONE ||
       !lq_icount_enabled() || first_cpu!=cpu || CPU_NEXT(cpu) ||
       cpu->cpu_index<0 || cpu->cpu_index>=ICOUNT_CPU_CLOCKS)return -ENOTSUP;
    if(cpu->icount_budget || cpu->icount_extra || cpu->neg.icount_decr.u16.low ||
       !cpu_work_list_empty(cpu))return -EBUSY;
    return 0;
}

static bool reservation_clock_equal(const LqClock *a,const LqClock *b)
{
    return a->now_ps==b->now_ps && a->phase==b->phase && a->hz==b->hz &&
           a->period_num==b->period_num;
}

static int reserve_window(CPUState *cpu,int64_t event_ns,uint64_t *token,uint64_t *maximum_cycles)
{
    if(!token)return -EINVAL;
    int status=reservation_context(cpu);if(status)return status;
    if(lq_clock_reservation.cpu || icount_speculating)return -EBUSY;
    if(lq_clock_reservation.serial==UINT64_MAX)return -EOVERFLOW;
    LqTcgClockSample saved;
    status=lq_tcg_clock_capture(cpu,&saved);if(status)return status;
    if(lq_clock_compare(&saved.own,&saved.global))return -EAGAIN;
    int64_t delta=qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL,QEMU_TIMER_ATTR_ALL);
    uint64_t maximum=UINT64_MAX;LqClock limit=saved.own;
    if(event_ns<0){if(delta!=-1)return -ENOTSUP;}
    else{
        int64_t absolute,raw,edge;
        if(delta<=0)return -EAGAIN;
        if(__builtin_add_overflow(saved.reported_global_ns,delta,&absolute) || absolute!=event_ns)return -EXDEV;
        if(__builtin_sub_overflow(event_ns,saved.bias_ns,&raw) || raw<0 ||
           __builtin_mul_overflow(raw,INT64_C(1000),&edge) || edge>=LQ_TIME_NEVER)return -ERANGE;
        maximum=lq_clock_cycles_to(&saved.own,edge);
        if(!maximum || !lq_clock_advance(&limit,maximum))return -ERANGE;
    }
    unsigned prior=qatomic_read(&lq_restore_warp_depth);
    status=lq_tcg_clock_hold_native_warp(cpu,true);if(status)return status;
    lq_clock_reservation.cpu=cpu;
    lq_clock_reservation.token=++lq_clock_reservation.serial;
    lq_clock_reservation.saved=saved;
    lq_clock_reservation.rate_generation=qatomic_read(&lq_rate_generation);
    lq_clock_reservation.global_mirror_ns=icount_global_ns;
    lq_clock_reservation.close_until_ns=icount_close_until_ns;
    lq_clock_reservation.warp_start=timers_state.vm_clock_warp_start;
    lq_clock_reservation.prior_warp_depth=prior;
    lq_clock_reservation.waiting=qatomic_read(&icount_cpu_waiting[cpu->cpu_index]);
    lq_clock_reservation.bounded=event_ns>=0;
    lq_clock_reservation.deadline_delta=delta;lq_clock_reservation.limit=limit;
    seqlock_write_lock(&timers_state.vm_clock_seqlock,&timers_state.vm_clock_lock);
    icount_speculating=true;
    seqlock_write_unlock(&timers_state.vm_clock_seqlock,&timers_state.vm_clock_lock);
    *token=lq_clock_reservation.token;
    if(maximum_cycles)*maximum_cycles=maximum;
    return 0;
}

int lq_tcg_clock_reserve(CPUState *cpu,uint64_t *token)
{return reserve_window(cpu,-1,token,NULL);}
int lq_tcg_clock_reserve_window(CPUState *cpu,int64_t event_ns,uint64_t *token,uint64_t *maximum_cycles)
{
    if(event_ns<0 || !maximum_cycles || maximum_cycles==token)return -EINVAL;
    return reserve_window(cpu,event_ns,token,maximum_cycles);
}

static int reservation_live(CPUState *cpu,bool check_limit)
{
    int status=reservation_context(cpu);if(status)return status;
    if(lq_clock_reservation.cpu!=cpu)return -EINVAL;
    if(qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL,QEMU_TIMER_ATTR_ALL)!=lq_clock_reservation.deadline_delta)return -EXDEV;
    LqClock own=lq_clock_read(lq_cpu_clock_storage(cpu));
    LqClock global=lq_clock_read(&lq_global_clock);
    if(!icount_speculating || qatomic_read(&lq_restore_warp_depth)!=lq_clock_reservation.prior_warp_depth+1 ||
       lq_restore_warp_cpu!=cpu)return -EBUSY;
    if(qatomic_read(&lq_rate_generation)!=lq_clock_reservation.rate_generation ||
       qatomic_read_i64(&timers_state.qemu_icount_bias)!=lq_clock_reservation.saved.bias_ns ||
       timers_state.vm_clock_warp_start!=lq_clock_reservation.warp_start ||
       icount_global_ns!=lq_clock_reservation.global_mirror_ns ||
       !reservation_clock_equal(&global,&lq_clock_reservation.saved.global) ||
       !lq_tcg_capture_valid_clock(&own) || own.hz!=lq_clock_reservation.saved.own.hz ||
       own.period_num!=lq_clock_reservation.saved.own.period_num ||
       lq_clock_compare(&own,&lq_clock_reservation.saved.own)<0)return -EXDEV;
    if(check_limit && lq_clock_reservation.bounded && lq_clock_compare(&own,&lq_clock_reservation.limit)>0)return -ERANGE;
    return 0;
}

int lq_tcg_clock_reservation_publication(CPUState *cpu,bool *deferred)
{
    if(!deferred)return -EINVAL;
    if(!lq_clock_reservation.cpu){*deferred=false;return 0;}
    int status=reservation_live(cpu,true);if(status)return status;
    *deferred=true;return 0;
}

int lq_tcg_clock_reservation_sample(CPUState *cpu,uint64_t token,LqTcgClockSample *out)
{
    if(!out || !token || token!=lq_clock_reservation.token)return -EINVAL;
    int status=reservation_live(cpu,true);if(status)return status;
    LqTcgClockSample sample=lq_clock_reservation.saved;
    sample.own=lq_clock_read(lq_cpu_clock_storage(cpu));
    *out=sample;return 0;
}

int lq_tcg_clock_resolve(CPUState *cpu,uint64_t token,bool commit)
{
    int status=reservation_context(cpu);if(status)return status;
    if(lq_clock_reservation.cpu!=cpu || !token || token!=lq_clock_reservation.token)return -EINVAL;
    status=reservation_live(cpu,commit);if(status)return status;
    LqClock own=lq_clock_read(lq_cpu_clock_storage(cpu));
    /* Preflight is complete. Excluded writers/BQL keep the commit infallible.
     * Never clear exit_request or icount_decr.high: cancellation survives. */
    seqlock_write_lock(&timers_state.vm_clock_seqlock,&timers_state.vm_clock_lock);
    if(!commit){
        lq_cpu_clock_store(cpu,&lq_clock_reservation.saved.own);
        icount_close_until_ns=lq_clock_reservation.close_until_ns;
        qatomic_set(&icount_cpu_waiting[cpu->cpu_index],lq_clock_reservation.waiting);
    }else{
        lq_clock_store(&lq_global_clock,&own);
        icount_global_ns=lq_clock_projection(&own);
    }
    icount_speculating=false;
    seqlock_write_unlock(&timers_state.vm_clock_seqlock,&timers_state.vm_clock_lock);
    status=lq_tcg_clock_hold_native_warp(cpu,false);g_assert(!status);
    lq_clock_reservation.cpu=NULL;
    lq_clock_reservation.token=0;
    return 0;
}
