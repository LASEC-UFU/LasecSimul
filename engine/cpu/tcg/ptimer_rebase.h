/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_PTIMER_REBASE_H
#define LQEMU_TCG_PTIMER_REBASE_H
#include "hw/ptimer.h"

/* Translate an already restored native virtual ptimer to a later timeline.
 * Caller holds BQL, keeps the timer alive and excludes timer dispatch and
 * transactions across load, validation and application. No clock is changed.
 * apply=false checks the entire translation without mutation. A refusal also
 * leaves the timer unchanged. This is not a VMState input validator.
 */
int lq_tcg_ptimer_rebase(ptimer_state *timer, int64_t shift_ns, bool apply);
#endif
