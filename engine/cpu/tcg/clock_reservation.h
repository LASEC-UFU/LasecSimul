/* Private clock-only reservation. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_CLOCK_RESERVATION_H
#define LQEMU_TCG_CLOCK_RESERVATION_H
#include "clock_capture.h"
#include <stdbool.h>

/* Experimental, not installed in a provider or exposed through checked v2.
 * Owner/BQL, single rational CPU, completed slices and no queued CPU work.
 * Basic reserve excludes virtual timers; reserve_window seals the next one.
 * Caller excludes every other clock writer/observer, device callback, debug
 * mutation, CPU creation/retirement and frequency change until resolution.
 * This is NOT a CPU/RAM/device checkpoint and does not authorize Core grants.
 * Begin freezes global publication and native warp, retaining any prior hold.
 * Abort restores own time/phase and private scheduling hints, never rewinding
 * accepted global time. Commit publishes completed own time exactly once.
 * Raw executed-work/activity counters deliberately include discarded work;
 * CPU registers, memory, runner counters and cancellation are not restored.
 * Unsupported/invalid/stale operations preserve outputs and the live scope.
 * A failed resolution stays live: repair the violated precondition before
 * resolving; never resume normal execution or close a CPU with a live scope.
 */
int lq_tcg_clock_reserve(CPUState *,uint64_t *token);
/* Timer-bounded variant: event_ns must equal the next strictly future native
 * virtual deadline. Returns the maximum completed instruction units reaching
 * that edge (ceiling), including the initial fractional phase. The queue must
 * remain unchanged until resolution. No timer dispatch while reserved.
 * Abort remains possible after an accidental horizon overrun; publication
 * and commit refuse it. Outputs change only on successful activation. */
int lq_tcg_clock_reserve_window(CPUState *,int64_t event_ns,uint64_t *token,uint64_t *maximum_cycles);
int lq_tcg_clock_resolve(CPUState *,uint64_t token,bool commit);
/* Integration gate for publish_completed_single, before normal capture.
 * With a valid live reservation, reports deferred=true without publication;
 * with none, reports false so the original publication path runs unchanged.
 * Errors preserve the output. The caller still owns timer dispatch policy.
 */
int lq_tcg_clock_reservation_publication(CPUState *,bool *deferred);
/* Private read-only state of a live reserved clock, with matching token.
 * Validates the sealed domain/horizon and preserves output on refusal. */
int lq_tcg_clock_reservation_sample(CPUState *,uint64_t token,LqTcgClockSample *);
#endif
