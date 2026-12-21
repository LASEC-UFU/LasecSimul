/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_CLOCK_FREQUENCY_H
#define LQEMU_TCG_CLOCK_FREQUENCY_H
#include "clock_capture.h"
/* Owner/BQL, balanced inactive single CPU, exclusive clock producer. Exact
 * fraction-preserving change of all three owned timeline representations.
 * Native Clock tree propagation is the enclosing ARM instance transaction.
 * Validation does not mutate; refusal preserves output and state. */
int lq_tcg_clock_frequency(CPUState *,uint64_t hz,bool apply,LqClock *out);
#endif
