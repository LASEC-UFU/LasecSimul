/* Appended privately to arm_snapshot.c, inside the actual model owner.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "direct_checkpoint_capture.h"
#ifndef LQ_DIRECT_CAPTURE_COMPARE
#define LQ_DIRECT_CAPTURE_COMPARE 0
#endif
#ifndef LQ_DIRECT_CAPTURE_CORRUPT
#define LQ_DIRECT_CAPTURE_CORRUPT 0
#endif

static bool direct_zero(const void *data,size_t size)
{const uint8_t *p=data;for(size_t i=0;i<size;++i)if(p[i])return false;return true;}

static bool direct_known_exception(int value)
{
    if(value==-1 || (value>=EXCP_INTERRUPT && value<=EXCP_ATOMIC))return true;
    switch(value){
    case EXCP_UDEF:case EXCP_SWI:case EXCP_PREFETCH_ABORT:case EXCP_DATA_ABORT:
    case EXCP_IRQ:case EXCP_BKPT:case EXCP_EXCEPTION_EXIT:case EXCP_SEMIHOST:
    case EXCP_NOCP:case EXCP_INVSTATE:case EXCP_LAZYFP:case EXCP_UNALIGNED:case EXCP_DIVBYZERO:return true;
    default:return false;
    }
}

static int direct_cpu_fields(LqTcgArmRunner *runner,ARMv7MState *system,LqTcgArmCpuSnapshot *s)
{
    ARMCPU *arm=system->cpu;CPUState *cpu=CPU(arm);CPUARMState *e=&arm->env;
    const VMStateDescription *desc=CPU_GET_CLASS(cpu)->sysemu_ops->legacy_vmsd;
    if(!desc || !arm_numbers_supported(desc,arm) || !tcg_enabled() ||
       vmstate_cpu_common.version_id!=1 || vmstate_cpu_common.pre_save || vmstate_cpu_common.post_save ||
       !direct_zero(e->xregs,sizeof(e->xregs)) || e->pc || e->spsr ||
       !direct_zero(e->banked_spsr,sizeof(e->banked_spsr)) || !direct_zero(e->banked_r13,sizeof(e->banked_r13)) ||
       !direct_zero(e->banked_r14,sizeof(e->banked_r14)) || !direct_zero(e->usr_regs,sizeof(e->usr_regs)) ||
       !direct_zero(e->fiq_regs,sizeof(e->fiq_regs)) || !direct_zero(e->elr_el,sizeof(e->elr_el)) ||
       !direct_zero(e->sp_el,sizeof(e->sp_el)) || timer_expire_time_ns(arm->gt_timer[GTIMER_PHYS])!=-1 ||
       timer_expire_time_ns(arm->gt_timer[GTIMER_VIRT])!=-1)return -ENOTSUP;
    const uint32_t allowed_irq=CPU_INTERRUPT_HARD|CPU_INTERRUPT_EXITTB|CPU_INTERRUPT_HALT|CPU_INTERRUPT_DEBUG|CPU_INTERRUPT_RESET;
    if((uint32_t)cpu->halted>1 || ((uint32_t)cpu->interrupt_request&~allowed_irq) || !direct_known_exception(cpu->exception_index) ||
       e->halt_reason>HALT_WFE || e->event_register>1 || cpu->crash_occurred>1)return -ENOTSUP;
    int status=desc->pre_save?desc->pre_save(arm):0;if(status)return status<0?status:-EIO;
    s->cycles=runner->io->cycles;s->saved_ns=qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    s->halted=cpu->halted;s->interrupt_request=cpu->interrupt_request;s->exception_index=cpu->exception_index;
    s->halt_reason=e->halt_reason;s->event_register=e->event_register;s->crash_occurred=cpu->crash_occurred;
    s->powered_off=arm->power_state==PSCI_OFF;
    memcpy(s->regs,e->regs,sizeof(s->regs));s->xpsr=xpsr_read(e)&~XPSR_EXCP;
    s->exclusive_addr=e->exclusive_addr;s->exclusive_val=e->exclusive_val;s->exclusive_high=e->exclusive_high;
    s->syndrome=e->exception.syndrome;s->fsr=e->exception.fsr;s->fault_address=e->exception.vaddress;
    s->m[0]=e->v7m.vecbase[M_REG_NS];s->m[1]=e->v7m.basepri[M_REG_NS];s->m[2]=e->v7m.control[M_REG_NS];
    s->m[3]=e->v7m.ccr[M_REG_NS];s->m[4]=e->v7m.cfsr[M_REG_NS];s->m[5]=e->v7m.hfsr;
    s->m[6]=e->v7m.dfsr;s->m[7]=e->v7m.mmfar[M_REG_NS];s->m[8]=e->v7m.bfar;
    s->m[9]=e->v7m.mpu_ctrl[M_REG_NS];s->m[10]=e->v7m.exception;
    s->faultmask=e->v7m.faultmask[M_REG_NS];s->primask=e->v7m.primask[M_REG_NS];
    if(!arm_v7m_csselr_razwi(arm))memcpy(s->csselr,e->v7m.csselr,sizeof(s->csselr));
    s->scr=e->v7m.scr[M_REG_NS];s->other_sp=e->v7m.other_sp;
    s->has_fpu=cpu_isar_feature(aa32_vfp_simd,arm);
    if(s->has_fpu){
        for(unsigned i=0;i<32;++i)for(unsigned j=0;j<2;++j)s->vfp_words[i*2+j]=e->vfp.zregs[i].d[j];
        for(unsigned i=0;i<16;++i)if(i!=ARM_VFP_FPSCR)s->vfp_xregs[i]=e->vfp.xregs[i];
        s->fpscr=vfp_get_fpscr(e);
        memcpy(s->m_fp,e->v7m.fpcar,sizeof(e->v7m.fpcar));memcpy(s->m_fp+2,e->v7m.fpccr,sizeof(e->v7m.fpccr));
        memcpy(s->m_fp+4,e->v7m.fpdscr,sizeof(e->v7m.fpdscr));memcpy(s->m_fp+6,e->v7m.cpacr,sizeof(e->v7m.cpacr));s->m_fp[8]=e->v7m.nsacr;
    }
    s->mpu_regions=arm->pmsav7_dregion;s->mpu_rnr=e->pmsav7.rnr[M_REG_NS];
    memcpy(s->mpu_base,e->pmsav7.drbar,s->mpu_regions*sizeof(uint32_t));
    memcpy(s->mpu_size,e->pmsav7.drsr,s->mpu_regions*sizeof(uint32_t));
    memcpy(s->mpu_access,e->pmsav7.dracr,s->mpu_regions*sizeof(uint32_t));s->irq_line_state=e->irq_line_state;
    if(desc->post_save){int post=desc->post_save(arm);if(!status)status=post;}
    if(status)return status<0?status:-EIO;
    const uint32_t psr_mask=XPSR_NZCV|XPSR_Q|XPSR_GE|XPSR_IT|XPSR_T;
    if(arm->cpreg_vmstate_array_len || (s->regs[15]&1) || (s->regs[13]&3) || (s->xpsr&~psr_mask) ||
       (s->exclusive_addr!=UINT64_MAX && s->exclusive_addr>UINT32_MAX) || (s->m[0]&0x7f) || s->m[1]>255 ||
       (s->m[2]&~(s->has_fpu?7u:3u)) || (s->m[9]&~7u) || s->m[10]>=system->nvic.num_irq || s->m[10]==1 ||
       s->faultmask>1 || s->primask>1 || s->csselr[0]>R_V7M_CSSELR_INDEX_MASK || s->csselr[1]>R_V7M_CSSELR_INDEX_MASK ||
       (s->scr&~0x16u) || (s->other_sp&3) || ((s->m_fp[0]|s->m_fp[1])&7) ||
       (s->irq_line_state&~CPU_INTERRUPT_HARD) || s->irq_line_state!=(s->interrupt_request&CPU_INTERRUPT_HARD) ||
       s->powered_off!=(s->halt_reason==HALT_PSCI) || (s->powered_off && !s->halted) ||
       (!s->halted && s->halt_reason!=NOT_HALTED))return -ENOTSUP;
    uint32_t fpscr_mask=FPSR_NZCVQC_MASK|FPSR_CEXC_MASK|FPCR_AHP|FPCR_DN|FPCR_FZ|FPCR_RMODE_MASK;
    if(cpu_isar_feature(any_fp16,arm))fpscr_mask|=FPCR_FZ16;
    if(s->has_fpu && (s->fpscr&~fpscr_mask))return -ENOTSUP;
    for(unsigned i=0;i<s->mpu_regions;++i)
        if((s->mpu_base[i]&31) || (s->mpu_size[i]&~0xff3fu) || (s->mpu_access[i]&~0x173fu))return -ENOTSUP;
    return 0;
}

static int direct_controller_fields(ARMv7MState *system,LqTcgControllerSnapshot *s)
{
    SysTickState *tick=&system->systick[M_REG_NS];ARMv7MDwtState *dwt=&system->dwt;NVICState *nvic=&system->nvic;
    const VMStateDescription *nvic_desc=DEVICE_GET_CLASS(nvic)->vmsd,*tick_desc=DEVICE_GET_CLASS(tick)->vmsd,*dwt_desc=DEVICE_GET_CLASS(dwt)->vmsd;
    if(!nvic_desc || nvic_desc->version_id!=4 || !tick_desc || tick_desc->version_id!=3 ||
       !dwt_desc || dwt_desc->version_id!=1 || dwt_desc->pre_save || dwt_desc->post_save || dwt_desc->subsections ||
       lq_tcg_ptimer_core_find(tick->ptimer) || !nvic->num_prio_bits || nvic->num_prio_bits>8)return -ENOTSUP;
    s->num_irq=nvic->num_irq;s->priority_group=nvic->prigroup[M_REG_NS];
    if(s->priority_group>7)return -ENOTSUP;
    const unsigned unused_priority=(1u<<(8-nvic->num_prio_bits))-1;
    for(unsigned i=0;i<NVIC_MAX_VECTORS;++i){
        const VecInfo *live=&nvic->vectors[i];LqTcgSnapshotVector *v=&s->vectors[i];
        const int expected=i==ARMV7M_EXCP_RESET?-3:i==ARMV7M_EXCP_NMI?-2:i==ARMV7M_EXCP_HARD?-1:0;
        if((expected?live->prio!=expected:(live->prio<0 || live->prio>255)) || live->enabled>1 ||
           live->pending>1 || live->active>1 || live->level>1 || (i<NVIC_INTERNAL_VECTORS && live->level))return -ENOTSUP;
        *v=(LqTcgSnapshotVector){live->prio,live->enabled,live->pending,live->active,live->level};
        const bool unused=i<2 || i==7 || (i>=8 && i<=10) || i==13 || i>=s->num_irq;
        if(unused){if(v->priority!=(i==ARMV7M_EXCP_RESET?-3:0) || v->enabled || v->pending || v->active || v->level)return -ENOTSUP;}
        else if(i>=ARMV7M_EXCP_MEM && (v->priority&unused_priority))return -ENOTSUP;
        if((i==ARMV7M_EXCP_NMI || i==ARMV7M_EXCP_HARD || i==ARMV7M_EXCP_SVC || i==ARMV7M_EXCP_PENDSV || i==ARMV7M_EXCP_SYSTICK) && !v->enabled)return -ENOTSUP;
    }
    Clock *clocks[]={tick->refclk,tick->cpuclk,dwt->cpuclk};LqTcgSnapshotClock *targets[]={&s->ref_clock,&s->cpu_clock,&s->dwt_clock};
    for(unsigned i=0;i<3;++i){if(!clocks[i] || !clocks[i]->divider)return -ENOTSUP;
        *targets[i]=(LqTcgSnapshotClock){clock_get(clocks[i]),clocks[i]->multiplier,clocks[i]->divider};}
    s->systick_control=tick->control;s->legacy_tick=tick->tick;
    int status=lq_direct_checkpoint_ptimer(tick->ptimer,s);if(status)return status;
    const uint64_t selected=s->systick_control&4?s->cpu_clock.period:s->ref_clock.period;
    if((s->systick_control&~UINT32_C(0x10007)) || s->legacy_tick || s->timer_period!=(int64_t)(selected>>32) ||
       s->timer_period_frac!=(uint32_t)selected || (!clock_has_source(tick->refclk) && !(s->systick_control&4)) ||
       (s->timer_enabled && (!(s->systick_control&1) || !selected)))return -ENOTSUP;
    s->dwt_control=dwt->ctrl;s->demcr=dwt->demcr;s->dwt_count=dwt->count;s->dwt_since=dwt->since_ns;
    if((s->dwt_control&~UINT32_C(0x007fffff))!=UINT32_C(0x40000000) || (s->demcr&~UINT32_C(0x010d07f1)) ||
       s->vectors[ARMV7M_EXCP_DEBUG].enabled!=!!(s->demcr&(1u<<16)) || s->dwt_since<0)return -ENOTSUP;
    return 0;
}

static int direct_capture_numbers(LqTcgArmRunner *runner,LqTcgArmSnapshotState *s)
{
    ARMv7MState *system;int status=lq_tcg_arm_snapshot_context(runner,&system);if(status)return status;
    int64_t now=qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);if(now<0)return -ENOTSUP;
    status=direct_cpu_fields(runner,system,&s->cpu);
    if(!status)status=direct_controller_fields(system,&s->controllers);
    if(!status)status=lq_tcg_clock_capture(CPU(system->cpu),&s->saved_clock);
    if(!status && s->saved_clock.reported_global_ns!=now)status=-ENOTSUP;
    s->controllers.saved_ns=now;
    if(!status){
        uint8_t wire[LQ_TCG_CLOCK_WIRE_SIZE];LqTcgClockSample decoded;
        status=lq_tcg_clock_encode(&s->saved_clock,wire,sizeof(wire));
        if(!status)status=lq_tcg_clock_decode(wire,sizeof(wire),&decoded);
        if(!status)s->saved_clock=decoded;
    }
    if(!status)status=lq_tcg_clock_translate(&s->saved_clock,&s->saved_clock,&s->target_clock);
    if(!status)status=lq_direct_checkpoint_irq(runner,&s->cpu,&s->controllers,&s->irq);
    if(!status && s->irq.line_asserted!=!!(s->cpu.interrupt_request&CPU_INTERRUPT_HARD))status=-ENOTSUP;
    if(!status)status=lq_tcg_arm_snapshot_temporal(&s->saved_clock,&s->target_clock,&s->controllers,&s->temporal);
    if(!status){
        int index=s->cpu.exception_index;
        s->pending_service=index<0?LQ_TCG_SERVICE_NONE:index==EXCP_SEMIHOST?LQ_TCG_SERVICE_SEMIHOST:
            index==EXCP_ATOMIC?LQ_TCG_SERVICE_ATOMIC:index>=EXCP_INTERRUPT?LQ_TCG_SERVICE_ASYNC:LQ_TCG_SERVICE_ARCHITECTURAL;
        s->control_requests=s->cpu.interrupt_request&(CPU_INTERRUPT_HALT|CPU_INTERRUPT_DEBUG|CPU_INTERRUPT_RESET);
    }
    return status;
}

static int direct_capture_reference(LqTcgArmRunner *runner,LqTcgArmSnapshotState *s)
{
    uint8_t *blob=NULL;size_t size=0;
    int status=lq_tcg_arm_snapshot_capture(runner,&blob,&size);
    if(!status)status=lq_tcg_arm_snapshot_state(runner,blob,size,s);
    g_free(blob);return status;
}

#if LQ_DIRECT_CAPTURE_COMPARE
#include "direct_checkpoint_compare.inc"
#include "direct_checkpoint_synthetic.inc"
#endif

int lq_direct_checkpoint_capture(LqTcgArmRunner *runner,LqTcgArmSnapshotState *out)
{
    if(!out)return -EINVAL;
#if LQ_DIRECT_CAPTURE_COMPARE
    static __thread bool synthetic_done;
    if(!synthetic_done){if(!direct_synthetic_cpu(runner))return -EPROTO;synthetic_done=true;}
#endif
    LqTcgArmSnapshotState candidate={0};int status=direct_capture_numbers(runner,&candidate);
#if LQ_DIRECT_CAPTURE_CORRUPT
    if(!status)candidate.cpu.regs[7]^=1;
#endif
#if LQ_DIRECT_CAPTURE_COMPARE
    LqTcgArmSnapshotState reference={0};int old=direct_capture_reference(runner,&reference);
    if(!status && (old || !direct_capture_equal(&candidate,&reference))){
        fprintf(stderr,"Direct checkpoint plan differs from serialized reference\n");return -EPROTO;
    }
    fprintf(stderr,"directCheckpoint=%s\n",status?"fallback":"equal");
    if(status){if(!old)*out=reference;return old;}
#else
    if(status)return direct_capture_reference(runner,out);
#endif
    *out=candidate;return 0;
}
