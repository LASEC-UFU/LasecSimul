/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_EVENTS_H
#define LQEMU_TCG_ARM_EVENTS_H
#include "arm_run.h"
#include "lqemu/events.h"

typedef struct LqTcgArmEventResult {
    LqTcgArmRunResult run;
    LqEventStatus queue_status;
    size_t fired;
    uint64_t limit;
    bool ran;
    bool time_exhausted, counter_exhausted;
    int clock_status;
} LqTcgArmEventResult;

/* Initialized ARM runner, CPU owner, outside BQL, inside one native
 * prepare/process pair.
 * The caller keeps the model clock/rate consistent with native CPU time and
 * excludes external queue/rate writers. Queue time may lag the CPU after a
 * native service or an event limit; it may not lead the rounded CPU edge.
 * Dispatches due events under BQL, bounds the native allowance by the next
 * event, executes a resolved ARM slice and dispatches events through its end.
 * Events inside an instruction's model cycle are delivered at its completion,
 * retaining their original queue timestamp/order. This is instruction-atomic
 * icount behavior, not hardware cycle accuracy. Guest timer programming must
 * request an exit via the host's changed notification to refresh the horizon.
 * Does not warp sleeping CPUs, apply pacing, rebase clocks, or handle unknown
 * native services. Return 1 preserves such a service and leaves post-run events
 * pending. queue_status is explicit: STOPPED/LIMIT may follow side effects;
 * callers must resolve them before continuing execution. Negative preflight
 * refusal leaves clock, queue, CPU and output unchanged.
 */
int lq_tcg_arm_run_events(LqTcgArmRunner *, LqEvents *, LqClock *, uint64_t limit,
                         size_t event_limit, int (*execute)(CPUState *), LqTcgArmEventResult *);
/* Optional authoritative clock sample after execution, under owner/BQL. Allows
 * a native rate change within a slice without predicting time at the old rate.
 * Callback publishes only a valid non-regressive clock. Its failure is explicit
 * in clock_status after CPU effects; no post-run events are dispatched then. */
typedef int (*LqTcgArmClockRefresh)(void *, CPUState *, LqClock *);
typedef LqEventStatus (*LqTcgArmEventDispatch)(void *, LqEvents *, LqTime, size_t, size_t *);
typedef struct LqTcgArmEventHooks {
    LqTcgArmClockRefresh refresh;
    LqTcgArmEventDispatch dispatch;
    void *opaque;
    uint64_t *budget_profile_us; /* optional owner-only host-time diagnostic */
    /* Optional authoritative owner/BQL sample immediately before pre-dispatch,
     * including native rate changes between slices. Its rounded edge must not
     * precede queue time. A failure is
     * reported in clock_status without running queue callbacks or the CPU. */
    LqTcgArmClockRefresh prepare;
} LqTcgArmEventHooks;
/* Dispatch hooks run under BQL and must preserve event timestamps/order,
 * limits and owner context. They may merge a retained timer queue. */
int lq_tcg_arm_run_events_hooked(LqTcgArmRunner *, LqEvents *, LqClock *, uint64_t,
                                size_t, int (*)(CPUState *), const LqTcgArmEventHooks *, LqTcgArmEventResult *);
int lq_tcg_arm_run_events_sampled(LqTcgArmRunner *, LqEvents *, LqClock *, uint64_t limit,
                                 size_t event_limit, int (*execute)(CPUState *),
                                 LqTcgArmClockRefresh, void *, LqTcgArmEventResult *);
#endif
