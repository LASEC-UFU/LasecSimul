/* Appended after arm_checkpoint.inc in the instance owner.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "arm_checkpoint_api.h"
static int checkpoint_state(LqTcgArmInstance *in,LqCpuCheckpointState *out)
{
    if(strcmp(in->config.model,"cortex-m4f") || in->session || first_cpu!=in->cpu || CPU_NEXT(in->cpu))return -ENOTSUP;
    LqTcgClockSample clock;
    const bool active=lq_tcg_arm_checkpoint_active(in);
    int status=active?lq_tcg_clock_reservation_sample(in->cpu,arm_checkpoint->token,&clock):lq_tcg_clock_capture(in->cpu,&clock);
    if(status)return status;
    if(clock.mode!=LQ_TCG_CLOCK_RATIONAL)return -ENOTSUP;
    LqCpuCheckpointState result={.struct_size=sizeof(result),.generation=in->admission.generation,
        .start_cycles=in->io.cycles,.current_cycles=in->io.cycles,.deadline_ns=-1};
    result.own=(LqCpuClockState){clock.own.now_ps,clock.own.period_num,clock.own.hz,clock.own.phase,in->config.clock_hz};
    result.origin=result.own;
    if(active){
        const ArmCheckpoint *s=arm_checkpoint;
        result.flags=LQ_CPU_CHECKPOINT_ACTIVE|(s->deferred?LQ_CPU_CHECKPOINT_MMIO_BLOCKED:0)|
            (s->plan.controllers.timer_enabled?LQ_CPU_CHECKPOINT_TIMER_BOUNDED:0);
        result.token=s->token;result.start_cycles=s->plan.cpu.cycles;result.maximum_cycles=s->maximum_cycles;
        const LqClock *origin=&s->plan.saved_clock.own;
        result.origin=(LqCpuClockState){origin->now_ps,origin->period_num,origin->hz,origin->phase,in->config.clock_hz};
        if(s->plan.controllers.timer_enabled)result.deadline_ns=s->plan.controllers.timer_expiry;
    }
    if(qatomic_read(&in->cpu->interrupt_request)&CPU_INTERRUPT_HARD)result.flags|=LQ_CPU_CHECKPOINT_IRQ_LINE;
    *out=result;return 0;
}
int lq_tcg_arm_checkpoint_call(LqTcgArmInstance *in,unsigned operation,const void *input,LqCpuCheckpointState *out)
{
    if(!out)return -EINVAL;
    int status=operation_begin(in);if(status)return status;
    LqCpuCheckpointState result;
    if(operation==LQ_ARM_CHECKPOINT_QUERY)status=checkpoint_state(in,&result);
    else if(operation==LQ_ARM_CHECKPOINT_BEGIN || operation==LQ_ARM_CHECKPOINT_BEGIN_PREFIX){
        const LqCpuCheckpointConfig *c=input;
        if(!c || c->struct_size<sizeof(*c) || c->flags!=LQ_CPU_CHECKPOINT_EXPERIMENTAL || c->reserved0 || c->reserved1 ||
           c->generation!=in->admission.generation || !c->memory_limit)status=-EINVAL;
        else{
            size_t limit=(size_t)c->memory_limit;uint64_t token;
            if((uint64_t)limit!=c->memory_limit)status=-E2BIG;
            else status=operation==LQ_ARM_CHECKPOINT_BEGIN_PREFIX?lq_tcg_arm_checkpoint_begin_prefix(in,limit,&token):lq_tcg_arm_checkpoint_begin(in,limit,&token);
            if(!status){int sampled=checkpoint_state(in,&result);g_assert(!sampled);}
        }
    }else if(operation==LQ_ARM_CHECKPOINT_RESOLVE || operation==LQ_ARM_CHECKPOINT_COMMIT_PREFIX){
        const LqCpuCheckpointResolution *r=input;
        if(!r || r->struct_size<sizeof(*r) || r->reserved || r->commit>1 || r->generation!=in->admission.generation ||
           (operation==LQ_ARM_CHECKPOINT_COMMIT_PREFIX && r->commit!=1))status=-EINVAL;
        else{
            status=operation==LQ_ARM_CHECKPOINT_COMMIT_PREFIX?lq_tcg_arm_checkpoint_commit_prefix(in,r->token):lq_tcg_arm_checkpoint_resolve(in,r->token,r->commit!=0);
            if(!status){
                if(r->commit)qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL);
                int sampled=checkpoint_state(in,&result);g_assert(!sampled);
            }
        }
    }else status=-EINVAL;
    bql_unlock();if(!status)*out=result;return status;
}
