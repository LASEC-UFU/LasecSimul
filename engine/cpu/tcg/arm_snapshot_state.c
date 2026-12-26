/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "target/arm/cpu.h"
#include "arm_snapshot_internal.h"
#include "arm_snapshot_state.h"

static int vector_invariants(const LqTcgControllerSnapshot *state, unsigned bits)
{
    if (!bits || bits > 8) {
        return -ENOTSUP;
    }
    unsigned unused_priority = (1u << (8 - bits)) - 1;
    for (unsigned i = 0; i < G_N_ELEMENTS(state->vectors); ++i) {
        const LqTcgSnapshotVector *v = &state->vectors[i];
        bool unused = i < 2 || i == 7 || (i >= 8 && i <= 10) || i == 13 ||
                      i >= state->num_irq;
        if (unused) {
            int priority = i == ARMV7M_EXCP_RESET ? -3 : 0;
            if (v->priority != priority || v->enabled || v->pending || v->active || v->level) {
                return -EBADMSG;
            }
        } else if (i >= ARMV7M_EXCP_MEM && (v->priority & unused_priority)) {
            return -EBADMSG;
        }
        if ((i == ARMV7M_EXCP_NMI || i == ARMV7M_EXCP_HARD ||
             i == ARMV7M_EXCP_SVC || i == ARMV7M_EXCP_PENDSV ||
             i == ARMV7M_EXCP_SYSTICK) && !v->enabled) {
            return -EBADMSG;
        }
    }
    return 0;
}

static unsigned service(int index)
{
    if (index < 0) return LQ_TCG_SERVICE_NONE;
    if (index == EXCP_SEMIHOST) return LQ_TCG_SERVICE_SEMIHOST;
    if (index == EXCP_ATOMIC) return LQ_TCG_SERVICE_ATOMIC;
    return index >= EXCP_INTERRUPT ? LQ_TCG_SERVICE_ASYNC : LQ_TCG_SERVICE_ARCHITECTURAL;
}

int lq_tcg_arm_snapshot_state(LqTcgArmRunner *runner, const void *buf,
                             size_t size, LqTcgArmSnapshotState *out)
{
    if (!out) return -EINVAL;
    LqTcgArmSnapshotView view;
    int status = lq_tcg_arm_snapshot_envelope(runner, buf, size, &view);
    if (status) return status;
    uintptr_t input = (uintptr_t)buf, output = (uintptr_t)out;
    if ((output >= input && output - input < size) ||
        (input >= output && input - output < sizeof(*out))) return -EINVAL;
    ARMv7MState *system;
    status = lq_tcg_arm_snapshot_context(runner, &system);
    if (status) return status;
    g_autofree LqTcgArmSnapshotState *candidate = g_new0(LqTcgArmSnapshotState, 1);
    status = lq_tcg_arm_snapshot_cpu_view(system, &view, &candidate->cpu);
    if (!status) status = lq_tcg_arm_snapshot_controllers_view(system, &view, &candidate->controllers);
    if (!status) status = vector_invariants(&candidate->controllers, system->nvic.num_prio_bits);
    if (!status) status = lq_tcg_arm_snapshot_irq(runner, &candidate->cpu, &candidate->controllers, &candidate->irq);
    if (!status && candidate->irq.line_asserted != !!(candidate->cpu.interrupt_request & CPU_INTERRUPT_HARD)) {
        status = -EBADMSG;
    }
    LqTcgClockSample current;
    if (!status) status = lq_tcg_clock_capture(CPU(system->cpu), &current);
    if (!status) status = lq_tcg_clock_translate(&view.clock, &current, &candidate->target_clock);
    if (!status) status = lq_tcg_arm_snapshot_temporal(&view.clock, &candidate->target_clock,
                                                     &candidate->controllers, &candidate->temporal);
    if (!status) {
        candidate->saved_clock = view.clock;
        candidate->pending_service = service(candidate->cpu.exception_index);
        candidate->control_requests = candidate->cpu.interrupt_request &
            (CPU_INTERRUPT_HALT | CPU_INTERRUPT_DEBUG | CPU_INTERRUPT_RESET);
        *out = *candidate;
    }
    return status;
}
