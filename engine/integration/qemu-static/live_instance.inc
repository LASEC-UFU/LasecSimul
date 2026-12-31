/* Private live CPU/private RAM reservation, appended in the instance owner.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "live_memory.h"
#include "sysemu/cpu-timers.h"
bool lq_test_live_bound(LqTcgArmInstance *);
bool lq_test_live_pending(LqTcgArmInstance *);
int lq_test_live_bind(LqTcgArmInstance *,const LqLiveBinding *,uint32_t,uint64_t);
int lq_test_live_begin(LqTcgArmInstance *,bool,uint64_t,uint64_t,uint64_t,LqLiveReceipt *,uint64_t *);
int lq_test_live_sample(LqTcgArmInstance *,bool,LqLiveReceipt *);
int lq_test_live_resolve(LqTcgArmInstance *,uint64_t,bool,uint64_t,uint64_t,LqLiveReceipt *);
void lq_test_live_release(LqTcgArmInstance *);
bool lq_test_live_bound(LqTcgArmInstance *in){return lq_live_memory_bound(in->cpu);}
bool lq_test_live_pending(LqTcgArmInstance *in){return lq_test_live_bound(in) && lq_tcg_arm_checkpoint_active(in);}
void lq_test_live_release(LqTcgArmInstance *in){lq_live_memory_release(in->cpu);}
int lq_test_live_bind(LqTcgArmInstance *in,const LqLiveBinding *bindings,uint32_t count,uint64_t revision)
{
    int status=operation_begin(in);if(status)return status;ARMv7MState *system=NULL;
    status=checkpoint_context(in,&system);
    if(!status && arm_checkpoint)status=-EBUSY;
    if(!status && !live_prefix_nvic_selftest(&system->nvic))status=-EPROTO;
    if(!status)status=lq_live_memory_bind(&in->io,bindings,count,revision);
    bql_unlock();return status;
}
static int live_receipt(LqTcgArmInstance *in,LqLiveReceipt *out)
{
    LqCpuCheckpointState state={0};int status=checkpoint_state(in,&state);if(status)return status;
    out->struct_size=sizeof(*out);out->version=1;out->token=state.token;out->generation=state.generation;
    out->start_cycles=state.start_cycles;out->end_cycles=state.current_cycles;out->origin=state.origin;out->own=state.own;
    out->blocked=(state.flags&LQ_CPU_CHECKPOINT_MMIO_BLOCKED)!=0;out->raw_work=icount_get_raw();
    out->published_bytes=lq_live_memory_bytes(in->cpu);return 0;
}
int lq_test_live_begin(LqTcgArmInstance *in,bool future,uint64_t budget,uint64_t accepted,uint64_t revision,LqLiveReceipt *out,uint64_t *allowed)
{
    int status=operation_begin(in);if(status)return status;
    status=lq_live_memory_ready(in->cpu,revision);
    if(!status && arm_checkpoint)status=-EBUSY;
    if(!status && future){uint64_t token=0;status=lq_tcg_arm_checkpoint_begin_prefix(in,16*1024*1024,&token);
        if(!status)*allowed=MIN(budget,arm_checkpoint->maximum_cycles);
    }
    if(!status && !future){
        LqTcgClockSample sample;status=lq_tcg_clock_capture(in->cpu,&sample);
        if(!status){LqClock end=sample.own;
            if(!lq_clock_advance(&end,budget) || accepted>INT64_MAX || end.now_ps+(end.phase!=0)>(LqTime)accepted)status=-EAGAIN;
        }
        if(!status)*allowed=budget;
    }
    if(!status){out->revision=revision;status=live_receipt(in,out);g_assert(!status);}
    bql_unlock();return status;
}
int lq_test_live_sample(LqTcgArmInstance *in,bool future,LqLiveReceipt *out)
{
    int status=operation_begin(in);if(status)return status;
    if(!future)lq_live_memory_publish(in->cpu);
    status=live_receipt(in,out);
    if(!status){out->stage=future?LQ_LIVE_ACTIVE:LQ_LIVE_STEP;
        if(future && arm_checkpoint->deferred){ARMv7MState *system=NULL;
            out->prepare_status=checkpoint_context(in,&system);
            if(!out->prepare_status && !checkpoint_prefix_safe(arm_checkpoint,system))out->prepare_status=-ENOTSUP;
        }
    }
    bql_unlock();return status;
}
int lq_test_live_resolve(LqTcgArmInstance *in,uint64_t token,bool commit,uint64_t accepted,uint64_t revision,LqLiveReceipt *out)
{
    int status=operation_begin(in);if(status)return status;
    ArmCheckpoint *s=arm_checkpoint;
    if(!s || s->instance!=in || s->token!=token || !lq_test_live_bound(in)){bql_unlock();return -EINVAL;}
    LqLiveReceipt before={0};status=live_receipt(in,&before);
    if(!status && commit)status=lq_live_memory_ready(in->cpu,revision);
    if(!status && commit && (accepted>INT64_MAX || before.own.now_ps+(before.own.phase!=0)>(LqTime)accepted))status=-EAGAIN;
    const uint32_t syndrome=s->plan.origin.cpu.exception.syndrome;
    const bool deferred=s->deferred;
    int64_t raw=icount_get_raw();
    if(!status){lq_live_memory_resolving(in->cpu,commit);
        status=commit?lq_tcg_arm_checkpoint_commit_prefix(in,token):lq_tcg_arm_checkpoint_resolve(in,token,false);
        if(status)lq_live_memory_resolving(in->cpu,false);
    }
    if(!status){
        if(commit && deferred)ARM_CPU(in->cpu)->env.exception.syndrome=syndrome;
        if(commit)qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL);
        g_assert(icount_get_raw()==raw);
        status=live_receipt(in,out);g_assert(!status);
        out->stage=commit?LQ_LIVE_ACCEPTED:LQ_LIVE_ABORTED;out->revision=revision;out->start_cycles=before.start_cycles;
    }
    bql_unlock();return status;
}
