/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_EVENT_BUDGET_H
#define LQEMU_TCG_EVENT_BUDGET_H
#include "lqemu/time.h"

/* A nonzero witness that candidate cycles fit, or the actual finite limit.
 * With candidate=0, probe one cycle so callers can distinguish a zero request
 * from an exhausted clock. Does not change the clock. Most slices need only
 * the short edge projection, avoiding a wide division against INT64_MAX.
 */
static inline uint64_t lq_tcg_event_time_budget(const LqClock *clock, uint64_t candidate)
{
    LqTime edge;
    uint64_t probe = candidate ? candidate : 1;
    if (lq_clock_edge(clock, probe, &edge)) return probe;
    uint64_t representable = lq_clock_budget(clock, LQ_TIME_NEVER - 1);
    if (representable && !lq_clock_edge(clock, representable, &edge)) --representable;
    return representable;
}
#endif
