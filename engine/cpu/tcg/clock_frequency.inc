/* Appended to the accepted whole icount unit. No copied native layout/code.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "clock_frequency.h"
static bool frequency_rescale(const LqClock *before,uint64_t num,uint64_t den,LqClock *after)
{
    const uint64_t common=lq_gcd(before->phase,before->hz),phase_den=before->hz/common;
    if(den%phase_den)return false;
    *after=*before;after->period_num=num;after->hz=den;
    if(__builtin_mul_overflow(before->phase/common,den/phase_den,&after->phase))return false;
    return lq_tcg_capture_valid_clock(after);
}
int lq_tcg_clock_frequency(CPUState *cpu,uint64_t hz,bool apply,LqClock *out)
{
    if(!out || !hz || hz>LQ_PS_PER_SECOND)return -EINVAL;
    LqTcgClockSample current;int status=lq_tcg_clock_capture(cpu,&current);if(status)return status;
    if(current.mode!=LQ_TCG_CLOCK_RATIONAL || first_cpu!=cpu || CPU_NEXT(cpu) || !lq_tcg_clock_warp_held())return -ENOTSUP;
    if(icount_time_dilation!=1.0)return -ENOTSUP;
    if(cpu->icount_budget || cpu->icount_extra || cpu->neg.icount_decr.u16.low)return -EBUSY;
    LqClock counter=lq_clock_read(&lq_counter_clock);
    const int64_t raw=qatomic_read_i64(&timers_state.qemu_icount);
    if(raw<lq_counter_insns || !lq_clock_advance(&counter,raw-lq_counter_insns))return -ERANGE;
    uint64_t common=lq_gcd(LQ_PS_PER_SECOND,hz),num=LQ_PS_PER_SECOND/common,den=hz/common;
    const LqClock before[3]={current.own,current.global,counter};LqClock after[3];
    // Retain all fractional origins. Unreduced rates are intentional: a new
    // integer period can still start at an old non-integer picosecond.
    for(unsigned i=0;i<3;++i){uint64_t next;
        const uint64_t phase_den=before[i].hz/lq_gcd(before[i].phase,before[i].hz);
        if(__builtin_mul_overflow(den/lq_gcd(den,phase_den),phase_den,&next))return -ERANGE;
        den=next;
    }
    const uint64_t base_den=hz/common;
    if(__builtin_mul_overflow(num,den/base_den,&num) || num>UINT64_C(1000000000000000))return -ERANGE;
    for(unsigned i=0;i<3;++i)if(!frequency_rescale(&before[i],num,den,&after[i]))return -ERANGE;
    if(apply){
        seqlock_write_lock(&timers_state.vm_clock_seqlock,&timers_state.vm_clock_lock);
        qatomic_fetch_add(&lq_rate_generation,1);
        qatomic_set(&lq_rate_num,num);qatomic_set(&lq_rate_den,den);
        qatomic_fetch_add(&lq_rate_generation,1);
        lq_cpu_clock_store(cpu,&after[0]);lq_clock_store(&lq_global_clock,&after[1]);
        lq_clock_store(&lq_counter_clock,&after[2]);lq_counter_insns=raw;
        icount_cpu_ps_per_inst=(double)LQ_PS_PER_SECOND/hz;icount_time_dilation=1.0;
        ps_per_inst=icount_cpu_ps_per_inst;icount_global_ns=lq_clock_projection(&after[1]);
        seqlock_write_unlock(&timers_state.vm_clock_seqlock,&timers_state.vm_clock_lock);
    }
    *out=after[0];return 0;
}
