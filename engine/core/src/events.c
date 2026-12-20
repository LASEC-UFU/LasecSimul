/* Four-way indexed min-heap. SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/events.h"
#include <string.h>

static bool before(const LqEvent *a, const LqEvent *b) {
    return a->at < b->at || (a->at == b->at && (a->priority < b->priority ||
           (a->priority == b->priority && a->sequence < b->sequence)));
}
static void put(LqEvents *q, uint32_t at, LqEvent *e) { q->heap[at] = e; e->index = at; }
static uint32_t up(LqEvents *q, uint32_t at) {
    LqEvent *e = q->heap[at];
    while (at) {
        uint32_t parent = (at - 1) / 4;
        if (!before(e, q->heap[parent])) break;
        put(q, at, q->heap[parent]);
        at = parent;
    }
    put(q, at, e);
    return at;
}
static void down(LqEvents *q, uint32_t at) {
    LqEvent *e = q->heap[at];
    while ((uint64_t)at * 4 + 1 < q->count) {
        uint32_t first = at * 4 + 1, best = first;
        for (uint32_t i = first + 1; i < q->count && i - first < 4; ++i)
            if (before(q->heap[i], q->heap[best])) best = i;
        if (!before(q->heap[best], e)) break;
        put(q, at, q->heap[best]);
        at = best;
    }
    put(q, at, e);
}
void lq_event_init(LqEvent *e, LqEventCallback cb, void *opaque) {
    if (!e) return;
    memset(e, 0, sizeof(*e));
    e->at = LQ_TIME_NEVER; e->index = UINT32_MAX; e->callback = cb; e->opaque = opaque;
}
bool lq_events_init(LqEvents *q, LqEvent **storage, uint32_t capacity, LqTime origin) {
    if (!q || !storage || !capacity || capacity == UINT32_MAX || origin < 0 || origin == LQ_TIME_NEVER) return false;
    memset(q, 0, sizeof(*q));
    q->heap = storage; q->capacity = capacity; q->now = origin;
    return true;
}
LqEventStatus lq_events_schedule(LqEvents *q, LqEvent *e, LqTime at, uint32_t priority) {
    if (!q || !q->heap || !e || !e->callback || at < q->now || at == LQ_TIME_NEVER || (e->owner && e->owner != q) || (e->reservation && e->reservation != q)) return LQ_EVENT_ARGUMENT;
    if (q->sequence == UINT64_MAX) return LQ_EVENT_ORDER_EXHAUSTED;
    if (!e->owner && !e->reservation && (uint64_t)q->count + q->reserved >= q->capacity) return LQ_EVENT_FULL;
    if (!e->owner && e->reservation && !q->reserved) return LQ_EVENT_ARGUMENT;
    if (e->owner && (e->index >= q->count || q->heap[e->index] != e)) return LQ_EVENT_ARGUMENT;
    e->at = at; e->priority = priority; e->sequence = q->sequence++;
    if (!e->owner) {
        if (e->reservation) --q->reserved;
        e->owner = q;
        put(q, q->count++, e);
    }
    down(q, up(q, e->index));
    return LQ_EVENT_OK;
}
LqEventStatus lq_events_reserve(LqEvents *q, LqEvent *e) {
    if (!q || !q->heap || !e || !e->callback || (e->owner && e->owner != q) ||
        (e->reservation && e->reservation != q)) return LQ_EVENT_ARGUMENT;
    if (e->owner && (e->index >= q->count || q->heap[e->index] != e)) return LQ_EVENT_ARGUMENT;
    if (e->reservation == q) return LQ_EVENT_OK;
    if (!e->owner && (uint64_t)q->count + q->reserved >= q->capacity) return LQ_EVENT_FULL;
    e->reservation = q;
    if (!e->owner) ++q->reserved;
    return LQ_EVENT_OK;
}
bool lq_events_release(LqEvents *q, LqEvent *e) {
    if (!q || !e || e->reservation != q || (e->owner && e->owner != q)) return false;
    if (e->owner && (e->index >= q->count || q->heap[e->index] != e)) return false;
    if (!e->owner) {
        if (!q->reserved) return false;
        --q->reserved;
    }
    e->reservation = NULL;
    return true;
}
bool lq_events_cancel(LqEvents *q, LqEvent *e) {
    if (!q || !e || e->owner != q || e->index >= q->count || q->heap[e->index] != e) return false;
    uint32_t at = e->index;
    --q->count;
    if (at != q->count) {
        put(q, at, q->heap[q->count]);
        down(q, up(q, at));
    }
    q->heap[q->count] = NULL;
    e->owner = NULL; e->index = UINT32_MAX; e->at = LQ_TIME_NEVER;
    if (e->reservation == q) ++q->reserved;
    return true;
}
void lq_events_cancel_all(LqEvents *q) { if (q) while (q->count) lq_events_cancel(q, q->heap[0]); }
LqTime lq_events_next(const LqEvents *q) { return q && q->count ? q->heap[0]->at : LQ_TIME_NEVER; }
bool lq_events_stop(LqEvents *q) {
    if (!q || !q->running) return false;
    q->stop_requested = true;
    return true;
}
LqEventStatus lq_events_run(LqEvents *q, LqTime deadline, size_t limit, size_t *fired) {
    if (fired) *fired = 0;
    if (!q || !q->heap || q->running || deadline < q->now || deadline == LQ_TIME_NEVER) return LQ_EVENT_ARGUMENT;
    q->running = true; q->stop_requested = false;
    size_t n = 0;
    while (q->count && q->heap[0]->at <= deadline) {
        if (n == limit) { q->running = false; if (fired) *fired = n; return LQ_EVENT_LIMIT; }
        LqEvent *e = q->heap[0];
        q->now = e->at;
        lq_events_cancel(q, e);
        e->callback(q, e, e->opaque);
        ++n;
        if (q->stop_requested) { q->running = false; if (fired) *fired = n; return LQ_EVENT_STOPPED; }
    }
    q->now = deadline; q->running = false;
    if (fired) *fired = n;
    return LQ_EVENT_OK;
}
