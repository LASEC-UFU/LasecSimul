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
/* Same transaction, but global_ps must be exactly the earliest native virtual
 * timer deadline (whole ns). The owner must immediately service that queue
 * under the same BQL before yielding. Never permits skipping an earlier timer. */
int lq_tcg_clock_idle_native(CPUState *, const LqClock *expected, const LqClock *after,
                             LqTime global_ps, bool apply);
/* Shared-service rational variant. A halted CPU may catch up while its own
 * clock is behind already completed global time. Advance its own lattice;
 * retain max(current global, global_ps) instead of moving global backwards.
 * Every other validation, native-deadline and active-peer bound remains.
 * Caller owns the service domain and dispatches native timers under BQL. */
int lq_tcg_clock_idle_retained(CPUState *, const LqClock *expected, const LqClock *after,
                              LqTime global_ps, bool apply, bool native);
/* Resolve only already completed rational frontier and this CPU's rejoin as
 * native prepare would, without grants, timer dispatch or instruction charge.
 * Owner/BQL, balanced zero allowance; caller owns/excludes all clock writers. */
int lq_tcg_clock_join_completed(CPUState *);
/* All CPUs quiescent and unbound in the owned service domain. Align own/global
 * to the greatest completed instant, refusing pending native deadlines crossed.
 * No instruction/idle-cycle charge, dispatch or reset of fractional phase. */
int lq_tcg_clock_begin_completed(CPUState *);
/* Publish only already completed own time to the global frontier, including
 * the final WFI instruction. Owner/BQL, rational clock, no new own advancement
 * or instruction charge. Caller immediately services timers; slower CPUs bound
 * the frontier. This is not idle warp to an arbitrary future timestamp. */
int lq_tcg_clock_publish_completed(CPUState *);
/* Also returns the exact snapshot after publication. Valid for reuse only
 * while the caller retains BQL and no clock writer/callback has run. */
int lq_tcg_clock_publish_completed_sample(CPUState *, LqTcgClockSample *);

typedef struct LqTcgIdleStep {
    LqClock clock;
    LqTime edge;
    uint64_t cycles;
    bool native, native_due_now;
} LqTcgIdleStep;
/* Rational owner/BQL idle transaction: capture once, select the earliest
 * Core/native deadline and compute the first CPU cycle reaching it once.
 * The CPU must be halted without work. Caller excludes clock/timer writers
 * and immediately dispatches queues under the same BQL. queue_now bounds the
 * rounded CPU edge; expected_bias forbids a simultaneous native bias warp.
 * max_cycles protects the caller's local elapsed counter. No guest instruction
 * charge or allowance mutation. ENOENT means neither queue has a deadline.
 * Refusal leaves clocks, counters and output unchanged. Other active CPUs
 * still bound global advancement. This is not a general clock-set operation. */
int lq_tcg_clock_idle_next(CPUState *, LqTime core_deadline, LqTime queue_now,
                           int64_t expected_bias, uint64_t max_cycles, LqTcgIdleStep *);
#endif
