/* Appended to arm_instance.c. No native layout duplicated outside its unit.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "arm_checkpoint.h"
#include "clock_reservation.h"
#include "arm_snapshot_internal.h"
#include "exec/cpu-common.h"

typedef struct CheckpointPrefix {
    CPUARMState cpu;
    NVICState nvic;
} CheckpointPrefix;
typedef struct ArmCheckpoint {
    LqTcgArmInstance *instance;
    LqTcgArmSnapshotState plan;
    LqTcgArmCheckpointMemory *memory;
    uint64_t token;
    uint64_t maximum_cycles;
    bool deferred;
    bool deferred_instruction;
    CheckpointPrefix *prefix;
} ArmCheckpoint;
static ArmCheckpoint *arm_checkpoint;

bool lq_tcg_arm_checkpoint_active(const LqTcgArmInstance *instance)
{return arm_checkpoint && arm_checkpoint->instance==instance;}

int lq_tcg_arm_checkpoint_allowance(const LqTcgArmInstance *in,uint64_t requested,uint64_t *allowed)
{
    if(!allowed)return -EINVAL;
    if(!lq_tcg_arm_checkpoint_active(in)){*allowed=requested;return 0;}
    const ArmCheckpoint *s=arm_checkpoint;
    if(in->io.cycles<s->plan.cpu.cycles || in->io.cycles-s->plan.cpu.cycles>s->maximum_cycles)return -ERANGE;
    *allowed=MIN(requested,s->maximum_cycles-(in->io.cycles-s->plan.cpu.cycles));return 0;
}

static int checkpoint_context(LqTcgArmInstance *in,ARMv7MState **system)
{
    if(!in || !owner(in) || !bql_locked() || in->phase!=LQ_ARM_INSTANCE_READY)return -EINVAL;
    if(strcmp(in->config.model,"cortex-m4f") || in->session ||
       (in->admission.flags&LQ_CPU_IO_ADMISSION_ENABLED))return -ENOTSUP;
    if(!cpu_work_list_empty(in->cpu))return -EBUSY;
    return lq_tcg_arm_snapshot_context(&in->runner,system);
}
static int checkpoint_begin_common(LqTcgArmInstance *in,size_t limit,uint64_t *out,bool prefix)
{
    if(!out || !limit)return -EINVAL;
    ARMv7MState *system;int status=checkpoint_context(in,&system);if(status)return status;
    if(arm_checkpoint)return -EBUSY;
    ArmCheckpoint *s=g_try_new0(ArmCheckpoint,1);if(!s)return -ENOMEM;
    size_t size=0;uint8_t *blob=NULL;
    status=lq_tcg_arm_save(&in->runner,NULL,0,&size);
    if(!status){blob=g_try_malloc(size);if(!blob)status=-ENOMEM;}
    if(!status)status=lq_tcg_arm_save(&in->runner,blob,size,&size);
    if(!status)status=lq_tcg_arm_snapshot_state(&in->runner,blob,size,&s->plan);
    g_free(blob);
    if(!status && (s->plan.controllers.core_timer ||
       (s->plan.controllers.dwt_control&1) || s->plan.control_requests ||
       (s->plan.pending_service!=LQ_TCG_SERVICE_NONE && s->plan.pending_service!=LQ_TCG_SERVICE_ASYNC)))status=-ENOTSUP;
    if(!status)status=lq_tcg_arm_restore_cpu_plan_check(&in->runner,&s->plan.cpu);
    if(!status)status=lq_tcg_arm_restore_ptimer_check(system->systick[M_REG_NS].ptimer);
    if(!status)status=lq_tcg_arm_checkpoint_ptimer_unchanged(system->systick[M_REG_NS].ptimer,&s->plan.controllers);
    if(!status)status=lq_tcg_arm_checkpoint_memory_capture(&in->io,limit,&s->memory);
    if(!status && prefix){
        s->prefix=g_try_new(CheckpointPrefix,1);if(!s->prefix)status=-ENOMEM;
        else {s->prefix->cpu=ARM_CPU(in->cpu)->env;s->prefix->nvic=system->nvic;}
    }
    s->maximum_cycles=UINT64_MAX;
    if(!status)status=s->plan.controllers.timer_enabled?
        lq_tcg_clock_reserve_window(in->cpu,s->plan.controllers.timer_expiry,&s->token,&s->maximum_cycles):
        lq_tcg_clock_reserve(in->cpu,&s->token);
    if(status){lq_tcg_arm_checkpoint_memory_free(&s->memory);g_free(s->prefix);g_free(s);return status;}
    s->instance=in;arm_checkpoint=s;*out=s->token;return 0;
}
int lq_tcg_arm_checkpoint_begin(LqTcgArmInstance *in,size_t limit,uint64_t *out)
{return checkpoint_begin_common(in,limit,out,false);}
int lq_tcg_arm_checkpoint_begin_prefix(LqTcgArmInstance *in,size_t limit,uint64_t *out)
{return checkpoint_begin_common(in,limit,out,true);}
static bool checkpoint_prefix_safe(const ArmCheckpoint *s,const ARMv7MState *system)
{
    if(!s->prefix || !s->deferred_instruction || s->instance->cpu->exception_index>=0)return false;
    CPUARMState current=ARM_CPU(s->instance->cpu)->env;
    if(!current.thumb)return false;
    uint16_t op=0;if(lq_tcg_arm_checkpoint_code16(s->memory,current.regs[15],&op))return false;
    if(!((op&0xe000)==0x6000 || (op&0xf000)==0x5000 || (op&0xf000)==0x8000 || (op&0xf000)==0x9000))return false;
    for(unsigned i=0;i<16;++i)if(i!=13)current.regs[i]=s->prefix->cpu.regs[i];
    current.NF=s->prefix->cpu.NF;current.ZF=s->prefix->cpu.ZF;
    current.CF=s->prefix->cpu.CF;current.VF=s->prefix->cpu.VF;
    current.QF=s->prefix->cpu.QF;current.condexec_bits=s->prefix->cpu.condexec_bits;
    /* cpu_loop_exit_restore fills the interrupted instruction's data-abort
     * syndrome even though this barrier dispatched no guest exception.
     * It is translation restore scratch, not a retired system register. */
    current.exception.syndrome=s->prefix->cpu.exception.syndrome;
    return !memcmp(&current,&s->prefix->cpu,sizeof(current)) &&
        !memcmp(&system->nvic,&s->prefix->nvic,sizeof(system->nvic));
}
static int checkpoint_resolve_common(LqTcgArmInstance *in,uint64_t token,bool commit,bool prefix)
{
    ARMv7MState *system;int status=checkpoint_context(in,&system);if(status)return status;
    ArmCheckpoint *s=arm_checkpoint;
    if(!s || s->instance!=in || !token || token!=s->token)return -EINVAL;
    if(prefix && !s->prefix)return -ENOTSUP;
    if(commit && s->deferred && (!prefix || !checkpoint_prefix_safe(s,system)))return -EAGAIN;
    if(qatomic_read(&in->cpu->interrupt_request)&(CPU_INTERRUPT_HALT|CPU_INTERRUPT_DEBUG|CPU_INTERRUPT_RESET))return -EBUSY;
    for(unsigned i=NVIC_INTERNAL_VECTORS;i<s->plan.controllers.num_irq;++i)
        if(s->plan.controllers.vectors[i].level!=system->nvic.vectors[i].level)return -EXDEV;
    status=lq_tcg_arm_checkpoint_memory_check(s->memory);
    if(!status)status=lq_tcg_arm_restore_cpu_plan_check(&in->runner,&s->plan.cpu);
    if(!status)status=lq_tcg_arm_restore_ptimer_check(system->systick[M_REG_NS].ptimer);
    if(!status)status=lq_tcg_arm_checkpoint_ptimer_unchanged(system->systick[M_REG_NS].ptimer,&s->plan.controllers);
    if(status)return status;
    /* This final fallible operation checks the frozen clock and completes
     * it. All remaining abort operations use the owned prevalidated plan. */
    status=lq_tcg_clock_resolve(in->cpu,s->token,commit);if(status)return status;
    if(!commit){
        lq_tcg_arm_checkpoint_memory_commit(s->memory);
        lq_tcg_arm_checkpoint_cpu_commit(&in->runner,&s->plan.cpu);
        SysTickState *tick=&system->systick[M_REG_NS];ARMv7MDwtState *dwt=&system->dwt;
        tick->control=s->plan.controllers.systick_control;tick->tick=s->plan.controllers.legacy_tick;
        /* No guest MMIO or native dispatch crossed the reservation. The
         * ptimer is unchanged: leave its queue position/notifications intact. */
        dwt->ctrl=s->plan.controllers.dwt_control;dwt->demcr=s->plan.controllers.demcr;
        dwt->count=s->plan.controllers.dwt_count;dwt->since_ns=s->plan.controllers.dwt_since;
        lq_tcg_arm_restore_irq_commit(&system->nvic,&s->plan.controllers);
    }
    arm_checkpoint=NULL;lq_tcg_arm_checkpoint_memory_free(&s->memory);g_free(s->prefix);g_free(s);return 0;
}
int lq_tcg_arm_checkpoint_resolve(LqTcgArmInstance *in,uint64_t token,bool commit)
{return checkpoint_resolve_common(in,token,commit,false);}
int lq_tcg_arm_checkpoint_commit_prefix(LqTcgArmInstance *in,uint64_t token)
{return checkpoint_resolve_common(in,token,true,true);}
void lq_tcg_arm_checkpoint_before_mmio(CPUState *cpu,uintptr_t ra)
{
    ArmCheckpoint *s=arm_checkpoint;
    if(!s || s->instance->cpu!=cpu)return;
    s->deferred_instruction=ra && cpu->exception_index<0;
    s->deferred=true;s->instance->io.mmio_exit=true;
    cpu->exception_index=EXCP_INTERRUPT;
    if(ra)cpu_loop_exit_restore(cpu,ra);
    cpu_loop_exit(cpu);
}
void lq_tcg_arm_checkpoint_before_helper_memory(CPUState *cpu,uint64_t address,unsigned size)
{
    const ArmCheckpoint *s=arm_checkpoint;
    if(s && s->instance->cpu==cpu && !lq_tcg_arm_checkpoint_direct_memory(s->memory,address,size))
        lq_tcg_arm_checkpoint_before_mmio(cpu,0);
}
