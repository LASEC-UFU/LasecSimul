/* Included inside the native instance owner, before checkpoint methods.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "compact_frame.h"
#include "target/arm/internals.h"
#include "target/arm/gtimer.h"
#include "exec/exec-all.h"
#include "exec/tb-flush.h"
#include "exec/breakpoint.h"
#ifndef LQ_COMPACT_COMPARE
#define LQ_COMPACT_COMPARE 0
#endif
#ifndef LQ_COMPACT_CORRUPT_R7
#define LQ_COMPACT_CORRUPT_R7 0
#endif
#ifndef LQ_COMPACT_SKIP_FPU
#define LQ_COMPACT_SKIP_FPU 0
#endif
#ifndef LQ_COMPACT_SKIP_MPU
#define LQ_COMPACT_SKIP_MPU 0
#endif
#if LQ_COMPACT_COMPARE
#include "direct_checkpoint_compare.inc"
static bool compact_frame_synthetic(ARMCPU *);
#endif

/* This is a live same-CPU frame, not an importer of an untrusted archive.
 * Mutable ARM state is kept opaquely. All reachable mutable MPU arrays are
 * deep-copied; unsupported pointer-bearing profiles are refused explicitly. */
static int compact_frame_profile(ARMv7MState *system)
{
    ARMCPU *arm=system->cpu;CPUARMState *e=&arm->env;CPUState *cpu=CPU(arm);
    if(strcmp(object_get_typename(OBJECT(cpu)),"cortex-m4-arm-cpu") ||
       arm_feature(e,ARM_FEATURE_M_SECURITY) || arm_feature(e,ARM_FEATURE_V8) ||
       arm_feature(e,ARM_FEATURE_AARCH64) || arm->cpreg_array_len || arm->cpreg_vmstate_array_len ||
       !arm->pmsav7_dregion || arm->pmsav7_dregion>16 || !e->pmsav7.drbar || !e->pmsav7.drsr || !e->pmsav7.dracr ||
       e->pmsav8.rbar[0] || e->pmsav8.rbar[1] || e->pmsav8.rlar[0] || e->pmsav8.rlar[1] ||
       e->pmsav8.hprbar || e->pmsav8.hprlar || e->sau.rbar || e->sau.rlar || e->gicv3state ||
       e->tlb_fi || arm->wfxt_timer || e->serror.pending ||
       !arm->gt_timer[GTIMER_PHYS] || !arm->gt_timer[GTIMER_VIRT] ||
       timer_expire_time_ns(arm->gt_timer[GTIMER_PHYS])!=-1 || timer_expire_time_ns(arm->gt_timer[GTIMER_VIRT])!=-1 ||
       (system->dwt.ctrl&1) || lq_tcg_ptimer_core_find(system->systick[M_REG_NS].ptimer))return -ENOTSUP;
    const uint32_t allowed=CPU_INTERRUPT_HARD|CPU_INTERRUPT_EXITTB;
    if((qatomic_read(&cpu->interrupt_request)&~allowed) ||
       (cpu->exception_index>=0 && (cpu->exception_index<EXCP_INTERRUPT || cpu->exception_index>=EXCP_ATOMIC)))return -ENOTSUP;
    return 0;
}
static int compact_frame_capture(LqTcgArmInstance *in,ARMv7MState *system,CompactFrame *s)
{
    int status=compact_frame_profile(system);if(status)return status;
#if LQ_COMPACT_COMPARE
    static __thread bool tested;
    if(!tested){if(!compact_frame_synthetic(system->cpu))return -EPROTO;tested=true;}
#endif
    ARMCPU *arm=system->cpu;CPUState *cpu=CPU(arm);SysTickState *tick=&system->systick[M_REG_NS];ARMv7MDwtState *dwt=&system->dwt;
    if(!tick->refclk || !tick->cpuclk || !dwt->cpuclk)return -ENOTSUP;
    status=lq_tcg_clock_capture(cpu,&s->saved_clock);if(status)return status;
    if(s->saved_clock.mode!=LQ_TCG_CLOCK_RATIONAL)return -ENOTSUP;
    s->cpu.cycles=in->io.cycles;s->cpu.halted=cpu->halted;s->cpu.exception_index=cpu->exception_index;
    s->cpu.interrupt_request=qatomic_read(&cpu->interrupt_request);s->cpu.crash_occurred=cpu->crash_occurred;
    memcpy(&s->origin.cpu,&arm->env,sizeof(arm->env));memcpy(&s->origin.nvic,&system->nvic,sizeof(system->nvic));
    s->mpu_regions=arm->pmsav7_dregion;s->power_state=arm->power_state;
    size_t bytes=s->mpu_regions*sizeof(uint32_t);
    memcpy(s->mpu[0],arm->env.pmsav7.drbar,bytes);memcpy(s->mpu[1],arm->env.pmsav7.drsr,bytes);memcpy(s->mpu[2],arm->env.pmsav7.dracr,bytes);
    LqTcgControllerSnapshot *c=&s->controllers;
    c->saved_ns=qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);c->shift_ns=0;c->core_timer=false;
    c->num_irq=system->nvic.num_irq;c->priority_group=system->nvic.prigroup[M_REG_NS];
    _Static_assert(sizeof(VecInfo)==sizeof(LqTcgSnapshotVector),"review vector layout");
    _Static_assert(offsetof(VecInfo,prio)==offsetof(LqTcgSnapshotVector,priority),"review vector priority");
    _Static_assert(offsetof(VecInfo,level)==offsetof(LqTcgSnapshotVector,level),"review vector level");
    memcpy(c->vectors,system->nvic.vectors,sizeof(c->vectors));
    c->systick_control=tick->control;c->legacy_tick=tick->tick;
    c->dwt_control=dwt->ctrl;c->demcr=dwt->demcr;c->dwt_count=dwt->count;c->dwt_since=dwt->since_ns;
    s->clock[0]=tick->refclk;s->clock[1]=tick->cpuclk;s->clock[2]=dwt->cpuclk;s->ptimer=tick->ptimer;
    LqTcgSnapshotClock *clocks[]={&c->ref_clock,&c->cpu_clock,&c->dwt_clock};
    for(unsigned i=0;i<3;++i){if(!s->clock[i]->divider)return -ENOTSUP;
        *clocks[i]=(LqTcgSnapshotClock){clock_get(s->clock[i]),s->clock[i]->multiplier,s->clock[i]->divider};}
    status=lq_direct_checkpoint_ptimer(tick->ptimer,c);if(status)return status;
    s->pending_service=cpu->exception_index<0?LQ_TCG_SERVICE_NONE:LQ_TCG_SERVICE_ASYNC;s->control_requests=0;
    return 0;
}
static int compact_frame_check(LqTcgArmInstance *in,ARMv7MState *system,const CompactFrame *s)
{
    ARMCPU *arm=system->cpu;CPUARMState *e=&arm->env;const CPUARMState *old=&s->origin.cpu;
    SysTickState *tick=&system->systick[M_REG_NS];
    if(CPU(arm)!=in->cpu || e->features!=old->features || arm->pmsav7_dregion!=s->mpu_regions ||
       e->pmsav7.drbar!=old->pmsav7.drbar || e->pmsav7.drsr!=old->pmsav7.drsr || e->pmsav7.dracr!=old->pmsav7.dracr ||
       e->nvic!=old->nvic || e->boot_info!=old->boot_info || e->gicv3state!=old->gicv3state || e->tlb_fi ||
       memcmp(e->cpu_breakpoint,old->cpu_breakpoint,sizeof(e->cpu_breakpoint)) ||
       memcmp(e->cpu_watchpoint,old->cpu_watchpoint,sizeof(e->cpu_watchpoint)) ||
       tick->refclk!=s->clock[0] || tick->cpuclk!=s->clock[1] || system->dwt.cpuclk!=s->clock[2] || tick->ptimer!=s->ptimer ||
       system->nvic.cpu!=s->origin.nvic.cpu || system->nvic.num_irq!=s->origin.nvic.num_irq ||
       system->nvic.num_prio_bits!=s->origin.nvic.num_prio_bits || system->nvic.excpout!=s->origin.nvic.excpout ||
       system->nvic.sysresetreq!=s->origin.nvic.sysresetreq)return -EXDEV;
    const LqTcgSnapshotClock *clocks[]={&s->controllers.ref_clock,&s->controllers.cpu_clock,&s->controllers.dwt_clock};
    for(unsigned i=0;i<3;++i)if(clock_get(s->clock[i])!=clocks[i]->period ||
        s->clock[i]->multiplier!=clocks[i]->multiplier || s->clock[i]->divider!=clocks[i]->divider)return -EXDEV;
    return lq_tcg_arm_restore_ptimer_check(tick->ptimer);
}
static void compact_frame_cpu_store(ARMCPU *arm,const CompactFrame *s)
{
    CPUState *cpu=CPU(arm);
#if LQ_COMPACT_SKIP_FPU
    __typeof__(arm->env.vfp) current_fp=arm->env.vfp;
#endif
    memcpy(&arm->env,&s->origin.cpu,sizeof(arm->env));
#if LQ_COMPACT_SKIP_FPU
    arm->env.vfp=current_fp;
#endif
    const size_t bytes=s->mpu_regions*sizeof(uint32_t);
#if !LQ_COMPACT_SKIP_MPU
    memcpy(arm->env.pmsav7.drbar,s->mpu[0],bytes);memcpy(arm->env.pmsav7.drsr,s->mpu[1],bytes);memcpy(arm->env.pmsav7.dracr,s->mpu[2],bytes);
#endif
    arm->power_state=s->power_state;cpu->halted=s->cpu.halted;cpu->exception_index=s->cpu.exception_index;
    cpu->crash_occurred=s->cpu.crash_occurred;qatomic_set(&cpu->interrupt_request,s->cpu.interrupt_request);
}
static void compact_frame_cpu_commit(LqTcgArmInstance *in,const CompactFrame *s)
{
    ARMCPU *arm=ARM_CPU(in->cpu);CPUState *cpu=in->cpu;compact_frame_cpu_store(arm,s);
#if LQ_COMPACT_CORRUPT_R7
    arm->env.regs[7]^=1;
#endif
    cpu->watchpoint_hit=NULL;CPUWatchpoint *wp;
    QTAILQ_FOREACH(wp,&cpu->watchpoints,entry)wp->flags&=~BP_WATCHPOINT_HIT;
    in->io.cycles=s->cpu.cycles;in->io.granted=in->io.retracted=0;in->io.mmio_exit=false;
    cpu->neg.icount_decr.u16.low=0;cpu->icount_extra=cpu->icount_budget=0;
    arm_rebuild_hflags(&arm->env);tlb_flush(cpu);
    /* request_exit, icount_decr.high and raw work counts are deliberately
     * outside this frame. No native object graph, timer or queue is copied. */
}
#if LQ_COMPACT_COMPARE
#include "compact_frame_synthetic.inc"
#endif
