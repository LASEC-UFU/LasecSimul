/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "hw/core/cpu.h"
#include "qemu/main-loop.h"
#include "prepared_run.h"
#include "exit_gate.h"

#define CLOSED (UINT64_C(1) << 63)
#define ACTIVE (CLOSED - 1)

static bool owner(LqTcgExitGate *gate)
{
    if (!gate || !bql_locked()) return false;
    CPUState *cpu = gate->cpu;
    return cpu ? current_cpu == cpu && qemu_cpu_is_self(cpu) :
                 qatomic_read(&gate->state) == CLOSED;
}

bool lq_tcg_exit_gate_init(LqTcgExitGate *gate, CPUState *cpu, int *requested)
{
    if (!gate || !cpu || current_cpu != cpu || !qemu_cpu_is_self(cpu) ||
        !bql_locked() || qatomic_read(&cpu->running)) return false;
    *gate = (LqTcgExitGate) {.cpu = cpu, .requested = requested};
    return true;
}
bool lq_tcg_exit_gate_request(LqTcgExitGate *gate)
{
    if (!gate) return false;
    uint64_t state = qatomic_read(&gate->state);
    for (;;) {
        if ((state & CLOSED) || (state & ACTIVE) == ACTIVE) return false;
        uint64_t previous = qatomic_cmpxchg(&gate->state, state, state + 1);
        if (previous == state) break;
        state = previous;
    }
    if (gate->requested) qatomic_set(gate->requested, 1);
    bool accepted = lq_tcg_request_exit(gate->cpu);
    qatomic_fetch_sub(&gate->state, 1);
    return accepted;
}
bool lq_tcg_exit_gate_is_open(const LqTcgExitGate *gate)
{
    return gate && !(qatomic_load_acquire(&gate->state) & CLOSED);
}
bool lq_tcg_exit_gate_close(LqTcgExitGate *gate)
{
    if (!owner(gate)) return false;
    uint64_t state = qatomic_fetch_or(&gate->state, CLOSED);
    return !(state & ACTIVE);
}
bool lq_tcg_exit_gate_detach(LqTcgExitGate *gate)
{
    if (!owner(gate) || qatomic_load_acquire(&gate->state) != CLOSED) return false;
    gate->cpu = NULL;gate->requested = NULL;
    return true;
}
