/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_RESTORE_H
#define LQEMU_TCG_ARM_RESTORE_H
#include "arm_snapshot_state.h"
#include "hw/intc/armv7m_nvic.h"
#include "hw/ptimer.h"
/* Experimental aggregate restore for a realized private Cortex-M4F with a
 * native, unbound SysTick. Owner/BQL, no guest/timer dispatch in progress;
 * caller excludes all producers, clock writers and external IRQ writers.
 * Validates the complete immutable archive into owned storage before writes.
 * External IRQ levels must already match (board restoration is separate).
 * Native return-state services only; pending control/architectural services
 * and nonintegral-ns epoch shifts are explicitly unsupported for this path.
 * Success restores CPU/NVIC/SysTick/DWT and own clock at the current global
 * origin, preserving RAM, global/bias/raw icount. Prepared allowance is
 * canceled. Resume through native process/prepare and dispatch due timers.
 * Refusal preserves live state. This is not public backend/Core acceptance,
 * Core-bound timer load, arbitrary event-queue restoration or restart. */
int lq_tcg_arm_restore(LqTcgArmRunner *, const void *, size_t);

/* v3 Core-bound transaction on a single private CPU at a completed own/global
 * frontier, with its Core queue synchronized to that frontier. Same service,
 * board-line, immutable-input and writer exclusion rules as the native path.
 * Caller supplies the existing SysTick binding and a NEW logical host mapping
 * whose opaque storage outlives binding; the component validates saved phase
 * and offsets at current queue time. Queue/global/raw/RAM never rewind.
 * Requires the composed DWT logical-clock bridge. Timer scheduling is the last
 * fallible operation, before owned CPU/controller/clock commits. Notification
 * is deferred until all legs complete. Existing queue ties retain order and
 * the timer receives a fresh sequence; this is not whole-queue restoration.
 * Resume through native process/prepare, bounded by pending Core deadlines.
 * Native v2 input, foreign bindings, incomplete frontiers and unsupported
 * pending services are refused. No native VMState load or inline dispatch. */
int lq_tcg_arm_restore_core(LqTcgArmRunner *, const void *, size_t,
                            LqTcgPtimerCore *, const LqTcgPtimerHost *);

/* Composition-private helpers, only with an already validated plan and
 * unchanged owner/BQL context. No decoding or failure-returning work. */
void lq_tcg_arm_restore_irq_commit(NVICState *, const LqTcgControllerSnapshot *);
int lq_tcg_arm_restore_ptimer_check(ptimer_state *);
void lq_tcg_arm_restore_ptimer_commit(ptimer_state *, const LqTcgControllerSnapshot *);
#endif
