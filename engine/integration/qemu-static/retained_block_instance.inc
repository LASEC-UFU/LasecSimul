/* Appended after checkpoint API in the instance owner.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "retained_block.h"
#include "retained_memory.h"
#include "sysemu/cpu-timers.h"
#ifndef LQ_RETAIN_SKIP_TIME
#define LQ_RETAIN_SKIP_TIME 0
#endif
bool lq_test_retained_pending(LqTcgArmInstance *);
void lq_test_retained_release(LqTcgArmInstance *);
int lq_test_retained_instance(LqTcgArmInstance *,uint32_t,uint64_t,uint64_t,LqRetainedReceipt *);
typedef struct RetainedBlock {
    LqTcgArmInstance *instance;
    uint64_t token,generation;
    CompactFrame origin,future;
    LqRetainedMemory *memory;
    bool blocked;
} RetainedBlock;
static __thread RetainedBlock *retained_block;
static __thread RetainedBlock retained_storage;
static __thread uint64_t retained_serial;
bool lq_test_retained_pending(LqTcgArmInstance *in)
{return retained_block && retained_block->instance==in;}
void lq_test_retained_release(LqTcgArmInstance *in)
{
    g_assert(!lq_test_retained_pending(in));
    if(retained_storage.instance==in){lq_retained_memory_free(&retained_storage.memory);memset(&retained_storage,0,sizeof(retained_storage));}
}
static bool retained_clock_equal(const LqTcgClockSample *a,const LqTcgClockSample *b)
{
    return a->mode==b->mode && a->bias_ns==b->bias_ns && a->reported_global_ns==b->reported_global_ns &&
        !lq_clock_compare(&a->own,&b->own) && !lq_clock_compare(&a->global,&b->global) &&
        a->own.hz==b->own.hz && a->own.period_num==b->own.period_num && a->global.hz==b->global.hz && a->global.period_num==b->global.period_num;
}
static bool retained_origin_equal(const CompactFrame *a,const CompactFrame *b)
{
    return a->cpu.cycles==b->cpu.cycles && a->cpu.halted==b->cpu.halted && a->cpu.exception_index==b->cpu.exception_index &&
        a->cpu.interrupt_request==b->cpu.interrupt_request && a->cpu.crash_occurred==b->cpu.crash_occurred && a->power_state==b->power_state &&
        a->mpu_regions==b->mpu_regions && !memcmp(a->mpu,b->mpu,sizeof(a->mpu)) &&
        !memcmp(&a->origin.cpu,&b->origin.cpu,sizeof(a->origin.cpu)) &&
        !memcmp(a->origin.nvic.vectors,b->origin.nvic.vectors,sizeof(a->origin.nvic.vectors)) &&
        !memcmp(a->origin.nvic.sec_vectors,b->origin.nvic.sec_vectors,sizeof(a->origin.nvic.sec_vectors)) &&
        !memcmp(a->origin.nvic.prigroup,b->origin.nvic.prigroup,sizeof(a->origin.nvic.prigroup)) &&
        !memcmp(a->origin.nvic.itns,b->origin.nvic.itns,sizeof(a->origin.nvic.itns)) && a->origin.nvic.lockup==b->origin.nvic.lockup &&
        retained_clock_equal(&a->saved_clock,&b->saved_clock) && !memcmp(&a->controllers,&b->controllers,sizeof(a->controllers));
}
static LqRetainedReceipt retained_receipt(const RetainedBlock *s,bool active)
{
    const LqClock *clock=&s->future.saved_clock.own;
    return (LqRetainedReceipt){.struct_size=sizeof(LqRetainedReceipt),.version=1,.token=active?s->token:0,
        .start_cycles=s->origin.cpu.cycles,.end_cycles=s->future.cpu.cycles,
        .own={clock->now_ps,clock->period_num,clock->hz,clock->phase,s->instance->config.clock_hz},.raw_work=icount_get_raw(),.blocked=s->blocked};
}
int lq_test_retained_instance(LqTcgArmInstance *in,uint32_t operation,uint64_t token,uint64_t accepted,LqRetainedReceipt *out)
{
    int status=operation_begin(in);if(status)return status;
    if(operation==LQ_RETAIN_SEAL){
        ArmCheckpoint *checkpoint=arm_checkpoint;ARMv7MState *system=NULL;
        if(retained_block || !checkpoint || checkpoint->instance!=in || checkpoint->token!=token || retained_serial==UINT64_MAX){bql_unlock();return -EBUSY;}
        status=checkpoint_context(in,&system);
        if(!status && checkpoint->deferred && (!checkpoint->prefix || !checkpoint_prefix_safe(checkpoint,system)))status=-ENOTSUP;
        RetainedBlock *s=NULL;
        if(!status){s=&retained_storage;s->instance=in;memset(&s->future,0,sizeof(s->future));}
        LqTcgClockSample clock;
        if(!status)status=lq_tcg_clock_reservation_sample(in->cpu,token,&clock);
        if(!status){retained_capture_clock=&clock;status=compact_frame_capture(in,system,&s->future);retained_capture_clock=NULL;}
        /* The certified single-access instruction has NOT retired. TCG's
         * restore of its data-abort syndrome is translation scratch, not an
         * architectural effect of the completed prefix. Preserve the origin
         * value, as established by checkpoint_prefix_safe's complete check. */
        if(!status && checkpoint->deferred)s->future.origin.cpu.exception.syndrome=checkpoint->plan.origin.cpu.exception.syndrome;
        if(!status)status=lq_retained_memory_capture(checkpoint->memory,&s->memory);
        if(!status){s->origin=checkpoint->plan;s->instance=in;s->generation=in->admission.generation;s->blocked=checkpoint->deferred;
            status=lq_tcg_arm_checkpoint_resolve(in,token,false);}
        if(status){bql_unlock();return status;}
        /* Abort succeeded: only infallible copies/publication remain. */
        lq_retained_memory_origin(s->memory);s->token=++retained_serial;retained_block=s;*out=retained_receipt(s,true);
        bql_unlock();return 0;
    }
    RetainedBlock *s=retained_block;
    if(!s || s->instance!=in || s->token!=token){bql_unlock();return -EINVAL;}
    if(operation==LQ_RETAIN_APPLY){
        ARMv7MState *system=NULL;CompactFrame current={0};status=checkpoint_context(in,&system);
        if(!status && arm_checkpoint)status=-EBUSY;
        if(!status && s->generation!=in->admission.generation)status=-EXDEV;
        uint64_t edge=s->future.saved_clock.own.now_ps+(s->future.saved_clock.own.phase!=0);
        if(!status && accepted<edge && !LQ_RETAIN_SKIP_TIME)status=-EAGAIN;
        if(!status)status=compact_frame_check(in,system,&s->origin);
        if(!status)status=compact_frame_capture(in,system,&current);
        if(!status && !retained_origin_equal(&current,&s->origin))status=-EXDEV;
        if(!status)status=lq_retained_memory_check(s->memory);
        int64_t raw_before=icount_get_raw();
        if(!status)status=lq_tcg_clock_restore(in->cpu,&s->future.saved_clock,true);
        if(status){bql_unlock();return status;}
        lq_retained_memory_apply(s->memory);compact_frame_cpu_commit(in,&s->future);
        SysTickState *tick=&system->systick[M_REG_NS];ARMv7MDwtState *dwt=&system->dwt;
        tick->control=s->future.controllers.systick_control;tick->tick=s->future.controllers.legacy_tick;
        dwt->ctrl=s->future.controllers.dwt_control;dwt->demcr=s->future.controllers.demcr;dwt->count=s->future.controllers.dwt_count;dwt->since_ns=s->future.controllers.dwt_since;
        lq_compact_nvic_commit(&system->nvic,&s->future.origin.nvic);
        int published=lq_tcg_clock_publish_completed_single(in->cpu);g_assert(!published);qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL);
        g_assert(icount_get_raw()==raw_before);
    }else if(operation!=LQ_RETAIN_DISCARD){bql_unlock();return -EINVAL;}
    *out=retained_receipt(s,false);retained_block=NULL;bql_unlock();return 0;
}
