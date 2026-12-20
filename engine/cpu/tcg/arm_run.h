/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_RUN_H
#define LQEMU_TCG_ARM_RUN_H
#include "host_io.h"
#include "exit_gate.h"

typedef struct LqTcgArmRunner {
    LqTcgHostIo *io;
    int exit_requested;
    LqTcgExitGate exit_gate;
} LqTcgArmRunner;

typedef struct LqTcgArmRunResult {
    LqRunResult result;
    LqTcgPreparedResult native;
    bool has_stop;
    uint64_t atomic_services;
} LqTcgArmRunResult;

/* Live non-v8 ARMv7-M Main CPU/NVIC. Init fresh unpublished storage on owner
 * under BQL between slices. request_exit uses exit_gate: close/drain/detach
 * before releasing CPU/IO; retain the closed runner while producers can
 * still reference it. Other native producers need their own drain.
 */
int lq_tcg_arm_runner_init(LqTcgArmRunner *runner, LqTcgHostIo *io);
bool lq_tcg_arm_runner_request_exit(LqTcgArmRunner *runner);

/* Owner outside BQL, within the native icount prepare/process pair.
 * 0: public stop result valid; 1: native service required (e.g. atomic
 * fallback), has_stop=false and native exception retained; negative:
 * refused without execution or output modification. Native services must
 * be completed/accounted by the eventual full backend before publishing
 * a public result. This is not the full LqCpuEngine run implementation.
 */
int lq_tcg_arm_run_prepared(LqTcgArmRunner *runner, uint64_t limit,
                           int (*execute)(CPUState *), LqTcgArmRunResult *result);

/* Resolves native EXCP_ATOMIC using the exclusive single-instruction path
 * inside the same allowance and IO/accounting context. Other unknown
 * services remain explicit. No nested runs on the same owner thread.
 * This does not establish support for parallel vCPU scheduling/icount.
 */
int lq_tcg_arm_run_resolved(LqTcgArmRunner *runner, uint64_t limit,
                           int (*execute)(CPUState *), LqTcgArmRunResult *result);
/* Optional completion under the same BQL acquisition that composes the stop
 * result. CPU/IO accounting is complete. status is 0 for a known stop or 1 for
 * a native service; callback must not execute/reenter or destroy the CPU.
 * This lets event/clock completion remain one owner transaction. */
typedef void (*LqTcgArmCompletion)(void *, CPUState *, const LqRunResult *, int status);
int lq_tcg_arm_run_resolved_complete(LqTcgArmRunner *, uint64_t,
                                    int (*)(CPUState *), LqTcgArmCompletion, void *, LqTcgArmRunResult *);
#endif
