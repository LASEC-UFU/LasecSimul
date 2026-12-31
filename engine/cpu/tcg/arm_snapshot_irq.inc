/* Appended to the complete inventory-bound hw/intc/armv7m_nvic.c.
 * Native private algorithms stay in their original translation unit.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "arm_snapshot_internal.h"
#include "arm_snapshot_state.h"

int lq_tcg_arm_snapshot_irq(LqTcgArmRunner *runner,
                           const LqTcgArmCpuSnapshot *cpu,
                           const LqTcgControllerSnapshot *controllers,
                           LqTcgSnapshotIrq *out)
{
    if (!cpu || !controllers || !out) {
        return -EINVAL;
    }
    ARMv7MState *system;
    int status = lq_tcg_arm_snapshot_context(runner, &system);
    if (status) {
        return status;
    }
    ARMCPU *live = system->cpu;
    if (arm_feature(&live->env, ARM_FEATURE_M_SECURITY) ||
        live->env.v7m.aircr != R_V7M_AIRCR_BFHFNMINS_MASK) {
        return -ENOTSUP;
    }
    if (controllers->num_irq != system->nvic.num_irq ||
        controllers->num_irq > NVIC_MAX_VECTORS ||
        controllers->priority_group > 7 || cpu->m[10] >= controllers->num_irq) {
        return -EBADMSG;
    }
    /* Only the fields read by the native pure priority helpers are populated.
     * No QOM initialization, device realization, IRQ wiring or VMState hooks.
     */
    g_autofree ARMCPU *scratch_cpu = g_new0(ARMCPU, 1);
    g_autofree NVICState *scratch = g_new0(NVICState, 1);
    scratch_cpu->env.features = live->env.features;
    scratch_cpu->env.v7m.aircr = live->env.v7m.aircr;
    scratch_cpu->env.v7m.basepri[M_REG_NS] = cpu->m[1];
    scratch_cpu->env.v7m.primask[M_REG_NS] = cpu->primask;
    scratch_cpu->env.v7m.faultmask[M_REG_NS] = cpu->faultmask;
    scratch->cpu = scratch_cpu;
    scratch->num_irq = controllers->num_irq;
    scratch->prigroup[M_REG_NS] = controllers->priority_group;
    LqTcgSnapshotIrq result = {0};
    for (unsigned i = 0; i < controllers->num_irq; ++i) {
        const LqTcgSnapshotVector *v = &controllers->vectors[i];
        scratch->vectors[i] = (VecInfo) {
            .prio = v->priority, .enabled = v->enabled, .pending = v->pending,
            .active = v->active, .level = v->level,
        };
        result.active_count += !!v->active;
    }
    nvic_recompute_state(scratch);
    result.pending_vector = scratch->vectpending;
    result.pending_priority = scratch->vectpending_prio;
    result.active_priority = scratch->exception_prio;
    result.execution_priority = nvic_exec_prio(scratch);
    result.line_asserted = result.pending_priority < result.active_priority;
    result.can_take = armv7m_nvic_can_take_pending_exception(scratch);
    result.ipsr_active = cpu->m[10] && scratch->vectors[cpu->m[10]].active;
    *out = result;
    return 0;
}

#include "direct_checkpoint_irq.inc"
