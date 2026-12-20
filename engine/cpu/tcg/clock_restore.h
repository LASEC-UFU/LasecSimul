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

/* Native owner/BQL boundary, same context and lifetime guards as capture.
 * validate-only does not publish. Apply changes only the CPU's own timeline
 * (and its legacy diagnostic mirror), preserving global/bias/raw icount,
 * budget, registers and native device timers. Caller excludes clock writers.
 * This does not restore CPU/device state or authorize aggregate snapshot load.
 */
int lq_tcg_clock_restore(CPUState *cpu, const LqTcgClockSample *saved, bool apply);
#endif
