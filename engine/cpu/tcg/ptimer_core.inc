/* Appended after the full accepted ptimer.c with only its clock/timer calls
 * redirected by the component composition. Private layout is not duplicated.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/main-loop.h"
#include "ptimer_core.h"
#include "hw/core/cpu.h"

static LqTcgPtimerCore *core_timers;
static LqTcgPtimerCore *core_find(ptimer_state *s)
{
    for (LqTcgPtimerCore *r = core_timers; r; r = r->next) if (r->timer == s) return r;
    return NULL;
}
bool lq_tcg_ptimer_core_trace(ptimer_state *s)
{
    static int enabled = -1;
    static unsigned count;
    static int64_t minimum;
    if (enabled < 0) {
        const char *v = getenv("LASECSIMUL_LQEMU_TIMER_TRACE");
        enabled = v && !strcmp(v, "1");
        v = getenv("LASECSIMUL_LQEMU_TIMER_TRACE_FROM_NS");
        if (enabled && v && *v) {
            char *end;
            errno = 0;minimum = g_ascii_strtoll(v, &end, 10);
            g_assert(!errno && !*end && minimum >= 0);
        }
    }
    if (!enabled || s->limit != 167999 || s->period != 5 || count >= 48 || s->last_event < minimum) return false;
    g_assert(bql_locked());
    LqTcgPtimerCore *r = core_find(s);
    char message[512];
    snprintf(message, sizeof(message), "[LQEMU_TIMER] bound=%d tid=%d cpu=%d now=%" PRId64
        " last=%" PRId64 " next=%" PRId64 " period=%" PRId64 " frac=%u limit=%" PRIu64
        " queue=%" PRId64 "\n", !!r, qemu_get_thread_id(), current_cpu ? current_cpu->cpu_index : -1,
        qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL), s->last_event, s->next_event, s->period,
        s->period_frac, s->limit, r ? r->host.events->now : -1);
#ifdef _WIN32
    DWORD written;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), message, (DWORD)strlen(message), &written, NULL);
#endif
    fputs(message, stderr);fflush(stderr);++count;
    return true;
}
static void core_owner(LqTcgPtimerCore *r)
{
#ifdef _WIN32
    if (!bql_locked() || !qemu_thread_is_self(&r->owner)) {
        char message[192];DWORD written;
        snprintf(message, sizeof(message), "[LQEMU_OWNED] ptimer owner current=%lu expected=%lu bql=%d\n",
                 (unsigned long)GetCurrentThreadId(), (unsigned long)r->owner.tid, bql_locked());
        WriteFile(GetStdHandle(STD_ERROR_HANDLE), message, (DWORD)strlen(message), &written, NULL);
    }
#endif
    g_assert(bql_locked() && qemu_thread_is_self(&r->owner));
}
static int core_event_status(LqEventStatus status)
{
    return status == LQ_EVENT_FULL ? -ENOSPC :
           status == LQ_EVENT_ORDER_EXHAUSTED ? -EOVERFLOW : -EINVAL;
}
static void core_fail(LqTcgPtimerCore *r, int status)
{
    core_owner(r);
    if (r->status) return;
    r->status = status < 0 ? status : -EINVAL;
    lq_events_cancel(r->host.events, &r->event);
    timer_del(r->timer->timer);
    r->timer->enabled = 0;
    r->timer->need_reload = false;
    lq_events_stop(r->host.events);
    r->host.failed(r->host.opaque, r->status);
}
static void core_tick(LqEvents *q, LqEvent *event, void *opaque)
{
    LqTcgPtimerCore *r = opaque;
    bool acquire = !bql_locked();
    if (acquire) bql_lock();
    core_owner(r);
    g_assert(r->timer && q == r->host.events && event == &r->event && !r->executing);
    r->executing = true;
    if (!r->status) ptimer_tick(r->timer);
    r->executing = false;
    if (acquire) bql_unlock();
}
void lq_tcg_ptimer_core_init(LqTcgPtimerCore *r)
{
    memset(r, 0, sizeof(*r));
    lq_event_init(&r->event, core_tick, r);
}
int lq_tcg_ptimer_core_bind(LqTcgPtimerCore *r, ptimer_state *s, const LqTcgPtimerHost *host)
{
    if (!bql_locked() || !r || !s || !host || !host->events || !host->events->heap ||
        !host->now_ns || !host->deadline_ps || !host->failed || r->timer ||
        r->event.owner || r->event.reservation || core_find(s) || !s->timer ||
        s->in_transaction || s->enabled > 2 || r->event.callback != core_tick) return -EINVAL;
    bool pending = timer_pending(s->timer);
    if (pending != !!s->enabled) return -EINVAL;
    int64_t now = host->now_ns(host->opaque);
    if (now < 0) return -ERANGE;
    LqTime edge = LQ_TIME_NEVER;
    if (pending) {
        int status = host->deadline_ps(host->opaque, timer_expire_time_ns(s->timer), &edge);
        if (status) return status < 0 ? status : -EINVAL;
        if (edge < host->events->now || edge == LQ_TIME_NEVER) return -ERANGE;
    }
    LqEventStatus status = lq_events_reserve(host->events, &r->event);
    if (status != LQ_EVENT_OK) return core_event_status(status);
    if (pending) {
        status = lq_events_schedule(host->events, &r->event, edge, host->priority);
        if (status != LQ_EVENT_OK) {lq_events_release(host->events, &r->event);return core_event_status(status);}
    }
    /* No fallible operation remains after removing the native expiration. */
    timer_del(s->timer);
    r->timer = s; r->host = *host; r->last_now_ns = now; r->status = 0;
    qemu_thread_get_self(&r->owner);
    r->next = core_timers; core_timers = r;
    return 0;
}
static void core_remove(LqTcgPtimerCore *r)
{
    lq_events_cancel(r->host.events, &r->event);
    if (!lq_events_release(r->host.events, &r->event)) g_error("ptimer Core reservation lost");
    LqTcgPtimerCore **p = &core_timers;
    while (*p != r) {g_assert(*p);p = &(*p)->next;}
    *p = r->next;
    r->timer = NULL; r->next = NULL; r->executing = false;
}
int lq_tcg_ptimer_core_unbind(LqTcgPtimerCore *r)
{
    if (!bql_locked() || !r || !r->timer || !qemu_thread_is_self(&r->owner)) return -EINVAL;
    if (r->executing || r->timer->in_transaction) return -EBUSY;
    ptimer_transaction_begin(r->timer);ptimer_stop(r->timer);ptimer_transaction_commit(r->timer);
    core_remove(r);
    return 0;
}
static int64_t lq_ptimer_core_clock(ptimer_state *s, QEMUClockType clock)
{
    LqTcgPtimerCore *r = core_find(s);
    if (!r || clock != QEMU_CLOCK_VIRTUAL) return qemu_clock_get_ns(clock);
    core_owner(r);
    int64_t now = r->host.now_ns(r->host.opaque);
    if (now < r->last_now_ns || now < 0) {core_fail(r, -ERANGE);return r->last_now_ns;}
    r->last_now_ns = now;
    return now;
}
static void lq_ptimer_core_mod(ptimer_state *s, int64_t expires)
{
    LqTcgPtimerCore *r = core_find(s);
    if (!r) {timer_mod(s->timer, expires);return;}
    core_owner(r);
    if (r->status) {s->enabled = 0;s->need_reload = false;return;}
    LqTime edge;
    int status = r->host.deadline_ps(r->host.opaque, expires, &edge);
    if (status) {core_fail(r, status);return;}
    LqEventStatus scheduled = lq_events_schedule(r->host.events, &r->event, edge, r->host.priority);
    if (scheduled != LQ_EVENT_OK) core_fail(r, core_event_status(scheduled));
    else if (r->host.changed) r->host.changed(r->host.opaque);
}
static void lq_ptimer_core_del(ptimer_state *s)
{
    LqTcgPtimerCore *r = core_find(s);
    if (!r) {timer_del(s->timer);return;}
    core_owner(r);
    bool canceled = lq_events_cancel(r->host.events, &r->event);
    if (canceled && r->host.changed) r->host.changed(r->host.opaque);
}
static void lq_ptimer_core_free(ptimer_state *s)
{
    LqTcgPtimerCore *r = core_find(s);
    if (r) {core_owner(r);g_assert(!r->executing && !s->in_transaction);core_remove(r);}
    timer_free(s->timer);
}
static int core_vmstate_guard(void *opaque)
{
    return core_find(opaque) ? -ENOTSUP : 0;
}
/* The public legacy record keeps its existing wire fields/offsets from the
 * retained type. Guards prevent publishing an incomplete bound-timer record. */
const VMStateDescription vmstate_ptimer = {
    .name = "ptimer", .version_id = 1, .minimum_version_id = 1,
    .pre_save = core_vmstate_guard, .pre_load = core_vmstate_guard,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT8(enabled, ptimer_state), VMSTATE_UINT64(limit, ptimer_state),
        VMSTATE_UINT64(delta, ptimer_state), VMSTATE_UINT32(period_frac, ptimer_state),
        VMSTATE_INT64(period, ptimer_state), VMSTATE_INT64(last_event, ptimer_state),
        VMSTATE_INT64(next_event, ptimer_state), VMSTATE_TIMER_PTR(timer, ptimer_state),
        VMSTATE_END_OF_LIST()
    }
};
