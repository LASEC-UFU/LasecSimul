/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_EXIT_GATE_H
#define LQEMU_TCG_EXIT_GATE_H
#include "qemu/typedefs.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct LqTcgExitGate {
    CPUState *cpu;
    int *requested;
    uint64_t state;
} LqTcgExitGate;

/* Initialize fresh, unpublished storage on the CPU owner under BQL between
 * slices. requested, if non-NULL, is an atomic native int flag. The gate and
 * flag outlive all callers, including rejected calls after closure. Never
 * copy, reopen or reinitialize a published gate. No module-unload guarantee.
 */
bool lq_tcg_exit_gate_init(LqTcgExitGate *, CPUState *, int *requested);
/* Observation only; caller still owns gate storage and CPU lifetime. */
bool lq_tcg_exit_gate_is_open(const LqTcgExitGate *);
/* Other threads may request while gate storage remains live. Admission pins
 * the CPU/flag through their last access. A closed gate touches neither. */
bool lq_tcg_exit_gate_request(LqTcgExitGate *);
/* Owner: permanently stop admission. Nonblocking; false means admitted work
 * remains. Keep CPU/flag alive and retry, yielding without BQL if necessary.
 * True establishes the drain; no admitted callback can subsequently touch
 * the CPU. Does not drain native kicks, DMA or unrelated request producers.
 */
bool lq_tcg_exit_gate_close(LqTcgExitGate *);
/* Owner, after close/drain. Clears borrowed pointers, never frees the CPU or
 * gate. Rejected late calls are safe while the closed gate itself lives. */
bool lq_tcg_exit_gate_detach(LqTcgExitGate *);
#endif
