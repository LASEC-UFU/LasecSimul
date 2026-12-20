/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_RUN_H
#define LQEMU_TCG_ARM_RUN_H
#include "host_io.h"

typedef struct LqTcgArmRunner {
    LqTcgHostIo *io;
    int exit_requested;
} LqTcgArmRunner;

typedef struct LqTcgArmRunResult {
    LqRunResult result;
    LqTcgPreparedResult native;
    bool has_stop;
    uint64_t atomic_services;
} LqTcgArmRunResult;

/* Live non-v8 ARMv7-M Main CPU/NVIC. Init on owner under BQL between
 * slices. Context/IO/CPU lifetimes remain with the caller; stop and drain
 * foreign request producers before freeing or reinitializing them.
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
#endif
