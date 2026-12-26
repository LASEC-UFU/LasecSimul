/* Appended to arm_instance.c. No native layout duplicated outside its unit.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "arm_checkpoint.h"
#include "clock_reservation.h"
#include "arm_snapshot_internal.h"
#include "exec/cpu-common.h"

typedef struct ArmCheckpoint {
    LqTcgArmInstance *instance;
    LqTcgArmSnapshotState plan;
    LqTcgArmCheckpointMemory *memory;
    uint64_t token;
    uint64_t maximum_cycles;
    bool deferred;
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
int lq_tcg_arm_checkpoint_begin(LqTcgArmInstance *in,size_t limit,uint64_t *out)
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
    s->maximum_cycles=UINT64_MAX;
    if(!status)status=s->plan.controllers.timer_enabled?
        lq_tcg_clock_reserve_window(in->cpu,s->plan.controllers.timer_expiry,&s->token,&s->maximum_cycles):
        lq_tcg_clock_reserve(in->cpu,&s->token);
    if(status){lq_tcg_arm_checkpoint_memory_free(&s->memory);g_free(s);return status;}
    s->instance=in;arm_checkpoint=s;*out=s->token;return 0;
}
int lq_tcg_arm_checkpoint_resolve(LqTcgArmInstance *in,uint64_t token,bool commit)
{
    ARMv7MState *system;int status=checkpoint_context(in,&system);if(status)return status;
    ArmCheckpoint *s=arm_checkpoint;
    if(!s || s->instance!=in || !token || token!=s->token)return -EINVAL;
    if(commit && s->deferred)return -EAGAIN;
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
    arm_checkpoint=NULL;lq_tcg_arm_checkpoint_memory_free(&s->memory);g_free(s);return 0;
}
void lq_tcg_arm_checkpoint_before_mmio(CPUState *cpu,uintptr_t ra)
{
    ArmCheckpoint *s=arm_checkpoint;
    if(!s || s->instance->cpu!=cpu)return;
    s->deferred=true;s->instance->io.mmio_exit=true;
    cpu->exception_index=EXCP_INTERRUPT;
    if(ra)cpu_loop_exit_restore(cpu,ra);
    cpu_loop_exit(cpu);
}
