/* Appended to the real NVIC owner. Reuses only native pure priority helpers.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "direct_checkpoint_capture.h"
int lq_direct_checkpoint_irq(LqTcgArmRunner *runner,const LqTcgArmCpuSnapshot *cpu,
                             const LqTcgControllerSnapshot *controllers,LqTcgSnapshotIrq *out)
{
    if(!cpu || !controllers || !out)return -EINVAL;
    ARMv7MState *system;int status=lq_tcg_arm_snapshot_context(runner,&system);
    if(status)return status;
    ARMCPU *live=system->cpu;
    if(arm_feature(&live->env,ARM_FEATURE_M_SECURITY) ||
       live->env.v7m.aircr!=R_V7M_AIRCR_BFHFNMINS_MASK)return -ENOTSUP;
    if(controllers->num_irq!=system->nvic.num_irq || controllers->num_irq>NVIC_MAX_VECTORS ||
       controllers->priority_group>7 || cpu->m[10]>=controllers->num_irq ||
       cpu->m[1]!=live->env.v7m.basepri[M_REG_NS] || cpu->primask!=live->env.v7m.primask[M_REG_NS] ||
       cpu->faultmask!=live->env.v7m.faultmask[M_REG_NS] || cpu->m[10]!=live->env.v7m.exception)return -EXDEV;
    /* Unlike imported snapshots, these CPU masks are exactly the current
     * live values. A scratch NVIC can borrow that immutable CPU while pure
     * priority helpers execute. No ARMCPU allocation, wiring or callbacks. */
    _Static_assert(sizeof(NVICState)<=32768,"review checkpoint stack bound");
    NVICState scratch={0};scratch.cpu=live;scratch.num_irq=controllers->num_irq;
    scratch.prigroup[M_REG_NS]=controllers->priority_group;
    LqTcgSnapshotIrq result={0};
    for(unsigned i=0;i<controllers->num_irq;++i){
        const LqTcgSnapshotVector *v=&controllers->vectors[i];
        scratch.vectors[i]=(VecInfo){.prio=v->priority,.enabled=v->enabled,.pending=v->pending,.active=v->active,.level=v->level};
        result.active_count+=!!v->active;
    }
    nvic_recompute_state(&scratch);
    result.pending_vector=scratch.vectpending;result.pending_priority=scratch.vectpending_prio;
    result.active_priority=scratch.exception_prio;result.execution_priority=nvic_exec_prio(&scratch);
    result.line_asserted=result.pending_priority<result.active_priority;
    result.can_take=armv7m_nvic_can_take_pending_exception(&scratch);
    result.ipsr_active=cpu->m[10] && scratch.vectors[cpu->m[10]].active;
    *out=result;return 0;
}
