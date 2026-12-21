/* Core-bound CPU/NVIC/SysTick/DWT/own-clock transaction.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "target/arm/cpu.h"
#include "arm_restore.h"
#include "arm_restore_cpu.h"
#include "arm_snapshot_internal.h"
#include "sysemu/cpus.h"

static bool core_completed(const LqTcgClockSample *clock)
{
    return clock->mode == LQ_TCG_CLOCK_RATIONAL ?
        lq_clock_compare(&clock->own,&clock->global) == 0 :
        clock->legacy_own_ns == clock->legacy_global_ns;
}
int lq_tcg_arm_restore_core(LqTcgArmRunner *runner, const void *buf, size_t size,
                            LqTcgPtimerCore *route, const LqTcgPtimerHost *host)
{
    if (!route || !host) return -EINVAL;
    ARMv7MState *system;
    int status = lq_tcg_arm_snapshot_context(runner,&system);
    if (status) return status;
    CPUState *cpu = CPU(system->cpu);
    if (!cpu_work_list_empty(cpu) || system->nvic.lockup) return -EBUSY;
    if (first_cpu != cpu || CPU_NEXT(cpu)) return -ENOTSUP;
    SysTickState *systick = &system->systick[M_REG_NS];
    if (lq_tcg_ptimer_core_find(systick->ptimer) != route) return -EXDEV;
    g_autofree LqTcgArmSnapshotState *plan = g_new0(LqTcgArmSnapshotState,1);
    status = lq_tcg_arm_snapshot_state(runner,buf,size,plan);
    if (status) return status;
    if (!plan->controllers.core_timer) return -ENOTSUP;
    if (plan->control_requests ||
        (plan->cpu.exception_index != -1 && plan->cpu.exception_index != EXCP_INTERRUPT &&
         plan->cpu.exception_index != EXCP_HLT && plan->cpu.exception_index != EXCP_HALTED)) return -ENOTSUP;
    for (unsigned i = NVIC_INTERNAL_VECTORS; i < plan->controllers.num_irq; ++i)
        if (plan->controllers.vectors[i].level != system->nvic.vectors[i].level) return -EXDEV;
    LqTcgClockSample current;
    status = lq_tcg_clock_capture(cpu,&current);
    LqTcgClockDeadline frontier;
    if (!status) status = lq_tcg_clock_deadline(&current,&current,current.reported_global_ns,&frontier);
    if (status) return status;
    if (!core_completed(&current) || !core_completed(&plan->saved_clock)) return -ENOTSUP;
    if (!route->host.events || route->host.events->now != frontier.edge_ps) return -EXDEV;
    LqTcgPtimerHost target = *host;
    status = lq_tcg_ptimer_core_restore(route,&plan->controllers.bound_timer,&target,false);
    if (!status) status = lq_tcg_arm_restore_cpu_plan_check(runner,&plan->cpu);
    if (!status) status = lq_tcg_clock_restore(cpu,&plan->saved_clock,false);
    if (status) return status;
    status = lq_tcg_clock_hold_native_warp(cpu,true);
    if (status) return status;
    LqTcgPtimerHost deferred = target;deferred.changed = NULL;
    status = lq_tcg_ptimer_core_restore(route,&plan->controllers.bound_timer,&deferred,true);
    if (status) {
        int released = lq_tcg_clock_hold_native_warp(cpu,false);g_assert(released == 0);
        return status;
    }
    /* No decoding or host clock callbacks remain before publication. Clock
     * and hold commits below have already been validated under excluded writers.
     * The pure target mapping stays installed and alive. */
    route->host.changed = target.changed;
    lq_tcg_arm_restore_cpu_plan_commit(runner,&plan->cpu);
    systick->control = plan->controllers.systick_control;systick->tick = plan->controllers.legacy_tick;
    ARMv7MDwtState *dwt = &system->dwt;
    dwt->ctrl = plan->controllers.dwt_control;dwt->demcr = plan->controllers.demcr;
    dwt->count = plan->controllers.dwt_count;dwt->since_ns = plan->controllers.dwt_since;
    status = lq_tcg_clock_restore(cpu,&plan->saved_clock,true);g_assert(status == 0);
    lq_tcg_arm_restore_irq_commit(&system->nvic,&plan->controllers);
    arm_rebuild_hflags(&system->cpu->env);
    status = lq_tcg_clock_hold_native_warp(cpu,false);g_assert(status == 0);
    if (target.changed) target.changed(target.opaque);
    return 0;
}
