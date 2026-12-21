/* Appended after the full accepted ptimer.c and ptimer_core.inc; private
 * layout stays in its original unit. SPDX-License-Identifier: GPL-3.0-or-later */
#include "ptimer_snapshot.h"

LqTcgPtimerCore *lq_tcg_ptimer_core_find(ptimer_state *s)
{
    g_assert(bql_locked());return core_find(s);
}
int64_t lq_tcg_ptimer_core_now(ptimer_state *s)
{
    g_assert(core_find(s));return lq_ptimer_core_clock(s, QEMU_CLOCK_VIRTUAL);
}

static int snapshot_context(LqTcgPtimerCore *r)
{
    if (!bql_locked() || !r || !r->timer || !qemu_thread_is_self(&r->owner)) return -EINVAL;
    ptimer_state *s = r->timer;
    LqEvents *q = r->host.events;
    if (!q || !q->heap || !q->capacity || q->now < 0 || q->now == LQ_TIME_NEVER ||
        (uint64_t)q->count + q->reserved > q->capacity || core_find(s) != r ||
        r->event.reservation != q || r->event.callback != core_tick || r->event.opaque != r) return -EINVAL;
    if (r->status || r->executing || q->running || s->in_transaction || s->need_reload) return -EBUSY;
    if (!s->timer || timer_pending(s->timer) || s->enabled > 2) return -EXDEV;
    if (s->enabled) {
        if (r->event.owner != q || r->event.index >= q->count ||
            q->heap[r->event.index] != &r->event || r->event.at < q->now ||
            r->event.priority != r->host.priority) return -EXDEV;
    } else if (r->event.owner || !q->reserved || r->event.at != LQ_TIME_NEVER) return -EXDEV;
    return 0;
}
static int snapshot_duration(const LqTcgPtimerSnapshot *s, uint64_t count, int64_t *out)
{
    /* Native fractional multiplication uses signed 64-bit arithmetic. */
    if (count && ((uint64_t)s->period > INT64_MAX / count || s->period_frac > INT64_MAX / count)) return -ERANGE;
    uint64_t whole = count * s->period, frac = (count * s->period_frac) >> 32;
    if (whole > INT64_MAX - frac) return -ERANGE;
    *out = whole + frac;return 0;
}
static int snapshot_values(const LqTcgPtimerSnapshot *s, unsigned policy)
{
    if (s->version != LQ_TCG_PTIMER_SNAPSHOT_VERSION) return -EPROTONOSUPPORT;
    if (s->policy != policy) return -EXDEV;
    if (s->enabled > 2 || s->period < 0 || s->last_event < 0 || s->next_event < s->last_event ||
        s->native_now_ns < 0 || s->native_now_ns > INT64_MAX - 3 ||
        s->core_now_ps < 0 || s->core_now_ps == LQ_TIME_NEVER || s->probe_ps < s->core_now_ps ||
        s->probe_next_ps <= s->probe_ps || s->probe_next_ps == LQ_TIME_NEVER) return -EBADMSG;
    if (!s->enabled) return s->event_ps == LQ_TIME_NEVER ? 0 : -EBADMSG;
    if (s->event_ps < s->core_now_ps || s->event_ps == LQ_TIME_NEVER ||
        s->last_event > s->native_now_ns || (!s->period && !s->period_frac)) return -EBADMSG;
    int64_t duration, one;
    int status = snapshot_duration(s, s->delta, &duration);
    if (!status) status = snapshot_duration(s, 1, &one);
    if (status) return status;
    int64_t interval = s->next_event - s->last_event;
    if (!interval) return -ENOTSUP;
    bool matches = interval == duration;
    if (!matches && (policy & PTIMER_POLICY_WRAP_AFTER_ONE_PERIOD) && s->delta != UINT64_MAX) {
        status = snapshot_duration(s, s->delta + 1, &duration);
        if (status) return status;
        matches = interval == duration;
    }
    if (!s->delta && (policy & (PTIMER_POLICY_NO_IMMEDIATE_RELOAD |
                               PTIMER_POLICY_NO_IMMEDIATE_TRIGGER | PTIMER_POLICY_CONTINUOUS_TRIGGER))) matches |= interval == one;
    if (!matches) return -EBADMSG;
    /* Refuse values that would overflow or loop at the following native tick.
     * These guards are conservative; arbitrary callback edits remain its owner's responsibility. */
    if (s->enabled == 1) {
        uint64_t count = s->limit;
        if (count && (policy & PTIMER_POLICY_WRAP_AFTER_ONE_PERIOD)) {
            if (count == UINT64_MAX) return -ERANGE;
            ++count;
        } else if (!count && (policy & (PTIMER_POLICY_NO_IMMEDIATE_TRIGGER | PTIMER_POLICY_CONTINUOUS_TRIGGER))) count = 1;
        status = snapshot_duration(s, count, &duration);
        if (status) return status;
        if (count && !duration) return -ENOTSUP;
        if (duration > INT64_MAX - s->next_event) return -ERANGE;
    }
    return 0;
}
static int snapshot_edge(const LqTcgPtimerHost *host, int64_t ns, int64_t *edge)
{
    int status = host->deadline_ps(host->opaque, ns, edge);
    if (status) return status < 0 ? status : -EINVAL;
    return *edge < 0 || *edge == LQ_TIME_NEVER ? -ERANGE : 0;
}
int lq_tcg_ptimer_core_capture(LqTcgPtimerCore *r, LqTcgPtimerSnapshot *out)
{
    if (!out) return -EINVAL;
    int status = snapshot_context(r);
    if (status) return status;
    ptimer_state *s = r->timer;
    LqTcgPtimerSnapshot saved = {0};
    saved.version = LQ_TCG_PTIMER_SNAPSHOT_VERSION;saved.policy = s->policy_mask;
    saved.enabled = s->enabled;saved.priority = r->host.priority;
    saved.limit = s->limit;saved.delta = s->delta;saved.period_frac = s->period_frac;
    saved.period = s->period;saved.last_event = s->last_event;saved.next_event = s->next_event;
    saved.native_now_ns = r->host.now_ns(r->host.opaque);saved.core_now_ps = r->host.events->now;
    saved.event_ps = r->event.at;saved.event_sequence = r->event.sequence;
    if (saved.native_now_ns < r->last_now_ns || saved.native_now_ns < 0 || saved.native_now_ns > INT64_MAX - 3) return -ERANGE;
    status = snapshot_edge(&r->host, saved.native_now_ns + 2, &saved.probe_ps);
    if (!status) status = snapshot_edge(&r->host, saved.native_now_ns + 3, &saved.probe_next_ps);
    if (!status) status = snapshot_values(&saved, s->policy_mask);
    int64_t edge;
    if (!status && s->enabled) {
        status = snapshot_edge(&r->host, s->next_event, &edge);
        if (!status && edge != saved.event_ps) status = -EXDEV;
    }
    if (status) return status;
    *out = saved;return 0;
}
static int snapshot_rebase(int64_t saved, int64_t old_now, int64_t now, int64_t *edge)
{
    if (saved < old_now || saved == LQ_TIME_NEVER) return -EBADMSG;
    int64_t delta = saved - old_now;
    if (now >= LQ_TIME_NEVER - delta) return -ERANGE;
    *edge = now + delta;return 0;
}
int lq_tcg_ptimer_core_restore(LqTcgPtimerCore *r, const LqTcgPtimerSnapshot *saved,
                              const LqTcgPtimerHost *host, bool apply)
{
    if (!saved || !host || !host->now_ns || !host->deadline_ps || !host->failed) return -EINVAL;
    int status = snapshot_context(r);
    if (status) return status;
    LqTcgPtimerSnapshot s = *saved;
    LqTcgPtimerHost target = *host;
    LqEvents *q = r->host.events;
    status = snapshot_values(&s, r->timer->policy_mask);
    if (status) return status;
    if (target.events != q || target.priority != s.priority || q->now < s.core_now_ps ||
        target.now_ns(target.opaque) != s.native_now_ns) return -EXDEV;
    int64_t expected, actual, event = LQ_TIME_NEVER;
    status = snapshot_rebase(s.probe_ps, s.core_now_ps, q->now, &expected);
    if (!status) status = snapshot_edge(&target, s.native_now_ns + 2, &actual);
    if (!status && expected != actual) status = -EXDEV;
    if (!status) status = snapshot_rebase(s.probe_next_ps, s.core_now_ps, q->now, &expected);
    if (!status) status = snapshot_edge(&target, s.native_now_ns + 3, &actual);
    if (!status && expected != actual) status = -EXDEV;
    if (!status && s.enabled) {
        status = snapshot_rebase(s.event_ps, s.core_now_ps, q->now, &event);
        if (!status) status = snapshot_edge(&target, s.next_event, &actual);
        if (!status && actual != event) status = -EXDEV;
        if (!status && q->sequence == UINT64_MAX) status = -EOVERFLOW;
    }
    if (status || !apply) return status;
    /* Reservation guarantees space; schedule is the last fallible operation. */
    if (s.enabled) {
        LqEventStatus queued = lq_events_schedule(q, &r->event, event, target.priority);
        if (queued != LQ_EVENT_OK) return core_event_status(queued);
    } else {
        lq_events_cancel(q, &r->event);
    }
    ptimer_state *timer = r->timer;
    timer->enabled = s.enabled;timer->limit = s.limit;timer->delta = s.delta;
    timer->period = s.period;timer->period_frac = s.period_frac;
    timer->last_event = s.last_event;timer->next_event = s.next_event;
    timer->need_reload = false;
    r->host = target;r->last_now_ns = s.native_now_ns;
    if (target.changed) target.changed(target.opaque);
    return 0;
}
