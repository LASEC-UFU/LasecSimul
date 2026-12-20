/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_CLOCK_IDLE_H
#define LQEMU_TCG_CLOCK_IDLE_H
#include "clock_capture.h"
/* Owner under BQL, halted with no native work, balanced precise icount and
 * no replay/speculation. Caller excludes CPU/rate/clock writers.
 * expected is the exact current own clock; after must be its first cycle
 * boundary at/after global_ps, retaining the rate and lattice;
 * global_ps is the Core event timestamp (not the rounded CPU completion).
 * Rational clocks use the native rate representation captured from the CPU.
 * Legacy targets must be exactly representable as binary64 ns; no rounding
 * is accepted. Advances own/global monotonically without changing raw icount,
 * bias, allowance, activity counters or halt state. An active slower CPU bounds
 * global advancement (EAGAIN). A native-queue timer due before/at the target
 * also refuses the jump, so mixed routing cannot skip an untransferred event.
 * apply=false validates without publication.
 * Refusal leaves all state unchanged. This does not dispatch events or wake
 * a CPU, and is not authority to advance another board's clock.
 */
int lq_tcg_clock_idle(CPUState *, const LqClock *expected, const LqClock *after,
                      LqTime global_ps, bool apply);
#endif
