/* Optional atomic completion planning for multi-cycle CPU instructions.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_CPU_STEP_H
#define LQEMU_CPU_STEP_H
#include "cpu_checked.h"
#ifdef __cplusplus
extern "C" {
#endif
#define LQ_CPU_STEP_API_VERSION 1u
#define LQ_CPU_STEP_PHASE_API_VERSION 2u
typedef struct LqCpuStepPlan {
    uint64_t token,start_cycles;
    uint32_t cycles,pc; /* v1 full instruction/IRQ; v2 may be a phase. Byte PC. */
} LqCpuStepPlan;
typedef struct LqCpuStepApi {
    uint32_t api_version,struct_size;
    int (*begin)(LqCpu *,LqCpuStepPlan *);
    int (*finish)(LqCpu *,uint64_t token,LqCpuCheckedRun *);
    int (*cancel)(LqCpu *,uint64_t token);
} LqCpuStepApi;
/* Same owner/reentry/lifetime rules as checked v2. begin freezes CPU decode
 * and IRQ admission, without executing, touching backing, dispatching IO or
 * charging cycles. The host waits for the complete cycle edge, settles all
 * inputs, then calls finish once. IO samples those completion-time inputs.
 * set_irq may update external levels during the plan, for the NEXT admission.
 * Caller keeps code/SRAM stable; no DMA or mid-instruction memory arbitration.
 * Register/backing edits, reset and ordinary run are refused during a plan.
 * Read-only debug remains available. A zero-cycle plan reports a pending
 * exit/breakpoint. Exit requested before finish cancels without effects;
 * cancel/close discard the plan without executing or charging cycles.
 * Tokens are per-handle, monotonic across resets; stale tokens are refused.
 * Negative status preserves outputs; finish uses the ordinary checked run
 * diagnostic/progress contract. This is an optional instruction-atomic model,
 * not a physical per-bus-cycle MCU claim. Host owns virtual time and pacing. */
/* Version 2 has the same table layout and ownership rules. It additionally
 * allows a positive-cycle finish with zero retired instructions and no IRQ:
 * a data-dependent instruction phase has committed. Its IO effects and cycles
 * cannot be cancelled retroactively. Subsequent begin/finish drains the latched
 * instruction before IRQ admission; cancel/exit preserves committed phases.
 * Reset discards the partial instruction. A host requesting only v1 must
 * receive ENOTSUP before such an instruction has effects. Query v2 explicitly;
 * v1 providers remain usable for their original instruction set. */
const LqCpuStepApi *lq_cpu_step_api(const char *engine,uint32_t version);
#ifdef __cplusplus
}
#endif
#endif
