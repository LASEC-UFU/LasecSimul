/* Native-controller aggregate transaction after owned bounded preflight.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "target/arm/cpu.h"
#include "arm_restore.h"
#include "arm_restore_cpu.h"
#include "arm_snapshot_internal.h"
#include "sysemu/cpus.h"

int lq_tcg_arm_restore(LqTcgArmRunner *runner, const void *buf, size_t size)
{
    ARMv7MState *system;
    int status = lq_tcg_arm_snapshot_context(runner, &system);
    if (status) return status;
    CPUState *cpu = CPU(system->cpu);
    if (!cpu_work_list_empty(cpu) || system->nvic.lockup) return -EBUSY;
    g_autofree LqTcgArmSnapshotState *plan = g_new0(LqTcgArmSnapshotState, 1);
    status = lq_tcg_arm_snapshot_state(runner, buf, size, plan);
    if (status) return status;
    /* v3 is decoded for planning; its logical DWT/timer domain must never be
     * accidentally applied by this native-queue-only transaction. */
    if (plan->controllers.core_timer) return -ENOTSUP;
    if (!plan->temporal.exact_ns_origin || plan->control_requests ||
        (plan->cpu.exception_index != -1 && plan->cpu.exception_index != EXCP_INTERRUPT &&
         plan->cpu.exception_index != EXCP_HLT && plan->cpu.exception_index != EXCP_HALTED))
        return -ENOTSUP;
    for (unsigned i = NVIC_INTERNAL_VECTORS; i < plan->controllers.num_irq; ++i)
        if (plan->controllers.vectors[i].level != system->nvic.vectors[i].level) return -EXDEV;
    status = lq_tcg_arm_restore_ptimer_check(system->systick[M_REG_NS].ptimer);
    if (!status) status = lq_tcg_clock_restore(cpu, &plan->saved_clock, false);
    if (status) return status;
    status = lq_tcg_clock_hold_native_warp(cpu, true);
    if (status) return status;
    /* CPU application has its own complete preflight and cannot fail after
     * its first write. All remaining operations use the owned plan. Excluded
     * writers and retained BQL keep the earlier clock preflight valid. */
    status = lq_tcg_arm_restore_cpu(runner, buf, size);
    if (status) {
        int released = lq_tcg_clock_hold_native_warp(cpu, false);g_assert(released == 0);
        return status;
    }
    SysTickState *systick = &system->systick[M_REG_NS];
    ARMv7MDwtState *dwt = &system->dwt;
    systick->control = plan->controllers.systick_control;
    systick->tick = plan->controllers.legacy_tick;
    lq_tcg_arm_restore_ptimer_commit(systick->ptimer, &plan->controllers);
    dwt->ctrl = plan->controllers.dwt_control;dwt->demcr = plan->controllers.demcr;
    dwt->count = plan->controllers.dwt_count;dwt->since_ns = plan->controllers.dwt_since;
    status = lq_tcg_clock_restore(cpu, &plan->saved_clock, true);
    g_assert(status == 0);
    lq_tcg_arm_restore_irq_commit(&system->nvic, &plan->controllers);
    arm_rebuild_hflags(&system->cpu->env);
    status = lq_tcg_clock_hold_native_warp(cpu, false);g_assert(status == 0);
    return 0;
}
