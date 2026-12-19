/* Internal TCG adapter building block. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_PREPARED_RUN_H
#define LQEMU_TCG_PREPARED_RUN_H
#include "qemu/typedefs.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct LqTcgPreparedResult {
    uint64_t granted, slots;
    int exception;
    /* Native instruction-counter delta, excluding icount_cpu_skip time.
     * Precise icount serializes vCPUs. This is its guest instruction
     * accounting convention, not a hardware retirement model.
     */
    uint64_t instructions;
} LqTcgPreparedResult;

/* Called on the CPU owner, outside BQL, after icount_prepare_for_run and
 * before the matching icount_process_data. The existing timer budget remains
 * an upper bound. Invalid context returns false without changing CPU/result.
 * Slots are icount decrementer units, including any intentional icount skip;
 * they are NOT a physical-cycle or retired-instruction measurement.
 * This is not the complete public LqCpuEngine backend.
 */
bool lq_tcg_run_prepared(CPUState *cpu, uint64_t limit,
                        int (*execute)(CPUState *), LqTcgPreparedResult *result);
/* May be called from another thread while the caller keeps CPUState alive.
 * Requests return from an active slice; it does not inject an interrupt or
 * promise a sleeping CPU will resume guest code. No lifetime/admission fence.
 */
bool lq_tcg_request_exit(CPUState *cpu);
#endif
