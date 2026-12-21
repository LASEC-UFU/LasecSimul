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

/* Composition-private helpers, only with an already validated plan and
 * unchanged owner/BQL context. No decoding or failure-returning work. */
void lq_tcg_arm_restore_irq_commit(NVICState *, const LqTcgControllerSnapshot *);
int lq_tcg_arm_restore_ptimer_check(ptimer_state *);
void lq_tcg_arm_restore_ptimer_commit(ptimer_state *, const LqTcgControllerSnapshot *);
#endif
