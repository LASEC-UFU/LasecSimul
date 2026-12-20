/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_CLOCK_RESTORE_H
#define LQEMU_TCG_CLOCK_RESTORE_H
#include <stdbool.h>
#include "clock_wire.h"

/* Pure clock translation: keep the saved own-minus-global displacement at the
 * current global origin, retaining current bias, global clock and effective
 * rate. Rational phases are exact; legacy binary64 sums are rounded once to
 * nearest, ties to even, independently of long-double width. Both samples must
 * be valid records, modes/rates must agree and saved reported ns must not be
 * in the future. Refusal preserves out; inputs may alias it. */
int lq_tcg_clock_translate(const LqTcgClockSample *saved,
                           const LqTcgClockSample *current,
                           LqTcgClockSample *out);

typedef struct LqTcgClockDeadline {
    int64_t edge_ps; /* Core scheduling edge, rounded up, never NEVER */
    bool due, exact_ns_origin;
} LqTcgClockDeadline;

/* Rebase a native absolute-ns deadline into the current raw clock's Core-ps
 * domain. Due events schedule at current time; historical timer fields remain
 * separate. Requires a nonfuture exact global origin, not just its ns floor.
 * Binary64 arithmetic is exact before the final ceiling to integer ps.
 * exact_ns_origin says whether the native integer-ns shift alone preserves
 * phase. Refusal preserves out. This does not enqueue or execute any event. */
int lq_tcg_clock_deadline(const LqTcgClockSample *saved,
                          const LqTcgClockSample *current, int64_t saved_ns,
                          LqTcgClockDeadline *out);

/* Native owner/BQL boundary, same context and lifetime guards as capture.
 * validate-only does not publish. Apply changes only the CPU's own timeline
 * (and its legacy diagnostic mirror), preserving global/bias/raw icount,
 * budget, registers and native device timers. Caller excludes clock writers.
 * This does not restore CPU/device state or authorize aggregate snapshot load.
 */
int lq_tcg_clock_restore(CPUState *cpu, const LqTcgClockSample *saved, bool apply);
#endif
