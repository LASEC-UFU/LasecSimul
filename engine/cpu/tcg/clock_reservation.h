/* Private clock-only reservation. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_CLOCK_RESERVATION_H
#define LQEMU_TCG_CLOCK_RESERVATION_H
#include "clock_capture.h"
#include <stdbool.h>

/* Experimental, not installed in a provider or exposed through checked v2.
 * Owner/BQL, single rational CPU, completed slices, no virtual timers/work.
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
int lq_tcg_clock_resolve(CPUState *,uint64_t token,bool commit);
/* Integration gate for publish_completed_single, before normal capture.
 * With a valid live reservation, reports deferred=true without publication;
 * with none, reports false so the original publication path runs unchanged.
 * Errors preserve the output. The caller still owns timer dispatch policy.
 */
int lq_tcg_clock_reservation_publication(CPUState *,bool *deferred);
#endif
