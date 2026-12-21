/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "arm_snapshot_temporal.h"

static int64_t frontier(const LqTcgClockSample *clock)
{
    int64_t own = clock->mode == LQ_TCG_CLOCK_RATIONAL ?
        clock->own.now_ps / 1000 : (int64_t)clock->legacy_own_ns;
    return MAX(own + clock->bias_ns, clock->reported_global_ns);
}

static uint64_t duration(const LqTcgControllerSnapshot *s, uint64_t count)
{
    /* SysTick uses a 24-bit count and a 32.32-ns Clock period. */
    return count * s->timer_period + ((count * s->timer_period_frac) >> 32);
}

int lq_tcg_arm_snapshot_temporal(const LqTcgClockSample *saved,
                                const LqTcgClockSample *target,
                                const LqTcgControllerSnapshot *s,
                                LqTcgSnapshotTemporal *out)
{
    if (!saved || !target || !s || !out) return -EINVAL;
    LqTcgClockDeadline origin;
    int status = lq_tcg_clock_deadline(saved, target, saved->reported_global_ns, &origin);
    if (status) return status;
    if (s->saved_ns != (uint64_t)saved->reported_global_ns || s->shift_ns < 0 ||
        s->shift_ns != target->reported_global_ns - saved->reported_global_ns ||
        (!s->core_timer && (s->timer_last < s->shift_ns || s->dwt_since < s->shift_ns)) ||
        s->timer_next < s->timer_last || s->timer_delta > 0xffffff ||
        s->timer_period < 0 || s->timer_period > UINT32_MAX || s->timer_enabled > 1) return -EBADMSG;
    LqTcgSnapshotTemporal result = {
        .saved_frontier_ns = frontier(saved), .target_frontier_ns = frontier(target),
        .active = s->timer_enabled, .exact_ns_origin = origin.exact_ns_origin,
        .pending = {.edge_ps = -1},
    };
    if (s->core_timer) {
        const LqTcgPtimerSnapshot *t = &s->bound_timer;
        LqTcgClockDeadline saved_edge;
        status = lq_tcg_clock_deadline(saved,saved,saved->reported_global_ns,&saved_edge);
        if (status) return status;
        if (t->core_now_ps != saved_edge.edge_ps || s->timer_last > t->native_now_ns ||
            s->dwt_since > t->native_now_ns || t->probe_next_ps - t->probe_ps != 1000 ||
            t->probe_ps - t->core_now_ps <= 1000 || t->probe_ps - t->core_now_ps > 2000) return -EBADMSG;
        if (t->enabled) {
            int64_t delta, mapped;
            if (__builtin_mul_overflow(t->next_event - (t->native_now_ns + 2),INT64_C(1000),&delta) ||
                __builtin_add_overflow(t->probe_ps,delta,&mapped)) return -ERANGE;
            if (mapped != t->event_ps) return -EBADMSG;
            int64_t remaining = t->event_ps - t->core_now_ps;
            if (origin.edge_ps >= LQ_TIME_NEVER - remaining) return -ERANGE;
            result.pending = (LqTcgClockDeadline){origin.edge_ps + remaining,!remaining,origin.exact_ns_origin};
        }
    } else if (s->timer_last - s->shift_ns > result.saved_frontier_ns ||
               s->dwt_since - s->shift_ns > result.saved_frontier_ns) return -EBADMSG;
    result.interval_ns = s->timer_next - s->timer_last;
    if (result.active) {
        uint64_t count = MAX(s->timer_delta, UINT64_C(1));
        if (result.interval_ns != duration(s, count) &&
            result.interval_ns != duration(s, s->timer_delta + 1)) return -EBADMSG;
        if (s->timer_expiry != s->timer_next || (!s->core_timer && s->timer_expiry < s->shift_ns)) return -EBADMSG;
        if (!s->core_timer) status = lq_tcg_clock_deadline(saved, target, s->timer_expiry - s->shift_ns, &result.pending);
        if (status) return status;
    } else if (s->timer_expiry != -1) return -EBADMSG;
    *out = result;
    return 0;
}
