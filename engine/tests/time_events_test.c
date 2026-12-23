/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/events.h"
#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s\n", __LINE__, #x); ++failures; } } while (0)
static void clocks(void) {
    LqClock c, bulk;
    LqTime edge = 0;
    /* Zero advancement is identity even at fractional phase and near the
     * reserved timestamp. Invalid clocks must still be refused at zero. */
    for (uint64_t denominator=1;denominator<=257;denominator=denominator*2+1) {
        for (uint64_t phase=0;phase<denominator;++phase) {
            CHECK(lq_clock_init_ratio(&c, LQ_TIME_NEVER-2, 1000, denominator));
            c.phase=phase;bulk=c;
            CHECK(lq_clock_advance(&c,0) && !memcmp(&c,&bulk,sizeof(c)));
            edge=99;CHECK(lq_clock_edge(&c,0,&edge) && edge==c.now_ps+(phase!=0) && !memcmp(&c,&bulk,sizeof(c)));
            c.now_ps=LQ_TIME_NEVER-1;bulk=c;edge=99;
            CHECK(lq_clock_advance(&c,0) && !memcmp(&c,&bulk,sizeof(c)));
            CHECK(lq_clock_edge(&c,0,&edge)==(phase==0));
            CHECK(edge==(phase?99:LQ_TIME_NEVER-1) && !memcmp(&c,&bulk,sizeof(c)));
        }
    }
    CHECK(lq_clock_init(&c,0,16));
    for (unsigned invalid=0;invalid<6;++invalid) {
        LqClock bad=c;
        if(invalid==0)bad.now_ps=-1;
        if(invalid==1)bad.now_ps=LQ_TIME_NEVER;
        if(invalid==2)bad.hz=0;
        if(invalid==3)bad.hz=bad.period_num+1;
        if(invalid==4)bad.period_num=UINT64_C(1000000000000001);
        if(invalid==5)bad.phase=bad.hz;
        bulk=bad;edge=99;
        CHECK(!lq_clock_advance(&bad,0) && !lq_clock_edge(&bad,0,&edge));
        CHECK(edge==99 && !memcmp(&bad,&bulk,sizeof(bad)));
    }
    CHECK(!lq_clock_advance(NULL,0));
    CHECK(lq_clock_init(&c, 0, 168000000));
    CHECK(lq_clock_edge(&c, 1, &edge) && edge == 5953);
    CHECK(lq_clock_budget(&c, 5952) == 0 && lq_clock_budget(&c, 5953) == 1);
    CHECK(lq_clock_advance(&c, 1) && c.now_ps == 5952 && c.phase == 64000000);
    CHECK(lq_clock_budget(&c, 11904) == 0 && lq_clock_budget(&c, 11905) == 1);
    CHECK(lq_clock_edge(&c, 1, &edge) && edge == 11905);
    CHECK(lq_clock_init_ratio(&c, 0, 10, 3));
    CHECK(lq_clock_budget(&c, 10) == 3 && lq_clock_budget_before(&c, 10) == 2 && lq_clock_cycles_to(&c, 10) == 3);
    CHECK(lq_clock_budget(&c, 9) == 2 && lq_clock_budget_before(&c, 9) == 2 && lq_clock_cycles_to(&c, 9) == 3);
    CHECK(lq_clock_advance(&c, 1) && c.now_ps == 3 && c.phase == 1);
    CHECK(lq_clock_cycles_to(&c, 4) == 1 && lq_clock_budget(&c, 4) == 0);
    CHECK(lq_clock_init_ratio(&bulk, 3, 11, 4));
    bulk.phase = 1;
    CHECK(lq_clock_compare(&c, &bulk) == 1 && lq_clock_compare(&bulk, &c) == -1);
    bulk.phase = 2;
    CHECK(lq_clock_compare(&c, &bulk) == -1);
    CHECK(lq_clock_init_ratio(&bulk, 3, 20, 6));
    bulk.phase = 2;
    CHECK(lq_clock_compare(&c, &bulk) == 0);
    CHECK(!lq_clock_init_ratio(&c, 0, 1, 2));
    CHECK(lq_clock_init_ratio(&c, 0, 125000000000, 21000000)); // same 168 MHz period, unreduced ratio
    for (unsigned i = 0; i < 168000; ++i) CHECK(lq_clock_advance(&c, 1000));
    CHECK(c.now_ps == (LqTime)LQ_PS_PER_SECOND && c.phase == 0);
    // 1.5x dilation at 168 MHz, independently calculated: 3e12/(2*168e6).
    CHECK(lq_clock_init_ratio(&c, 0, UINT64_C(3000000000000), 336000000));
    bulk = c;
    for (unsigned i = 0; i < 168000; ++i) CHECK(lq_clock_advance(&c, 1000));
    CHECK(lq_clock_advance(&bulk, 168000000));
    CHECK(c.now_ps == INT64_C(1500000000000) && c.phase == 0);
    CHECK(lq_clock_compare(&c, &bulk) == 0);
    CHECK(lq_clock_init_ratio(&c, 0, UINT64_C(64000000000000), 168000000));
    CHECK(lq_clock_advance(&c, 168000000) && c.now_ps == INT64_C(64000000000000) && c.phase == 0);
    CHECK(lq_clock_init(&c, 0, 44100));
    for (unsigned i = 0; i < 44100; ++i) CHECK(lq_clock_advance(&c, 1));
    CHECK(c.now_ps == (LqTime)LQ_PS_PER_SECOND && c.phase == 0);
    CHECK(lq_clock_init(&c, 137, 999999937));
    bulk = c;
    for (unsigned i = 0; i < 100000; ++i) CHECK(lq_clock_advance(&c, 12345));
    CHECK(lq_clock_advance(&bulk, UINT64_C(1234500000)));
    CHECK(c.now_ps == bulk.now_ps && c.phase == bulk.phase);
    // Both products overflow 64 bits, but the final 100-day time fits.
    CHECK(lq_clock_init(&c, 0, UINT64_C(4000000000)));
    CHECK(lq_clock_budget(&c, INT64_C(8640000000000000000)) == UINT64_C(4000000000) * 8640000);
    CHECK(lq_clock_advance(&c, UINT64_C(4000000000) * 8640000));
    CHECK(c.now_ps == INT64_C(8640000000000000000) && c.phase == 0);
    CHECK(lq_clock_budget(&c, c.now_ps + 1000) == 4);
    bulk = c;
    CHECK(!lq_clock_advance(&c, UINT64_MAX) && c.now_ps == bulk.now_ps && c.phase == bulk.phase);
    CHECK(!lq_clock_init(&c, -1, 100) && c.now_ps == bulk.now_ps);
    CHECK(!lq_clock_init(&c, 0, 0) && !lq_clock_init(&c, 0, LQ_PS_PER_SECOND + 1));
    CHECK(lq_clock_init(&c, LQ_TIME_NEVER - 2, LQ_PS_PER_SECOND));
    CHECK(lq_clock_advance(&c, 1) && !lq_clock_advance(&c, 1));
    // Any returned budget is maximal and cannot pass an event even at fractional phase.
    for (uint64_t hz = 13; hz < UINT64_C(1000000000000); hz = hz * 7 + 3) {
        CHECK(lq_clock_init(&c, 0, hz) && lq_clock_advance(&c, 123));
        for (unsigned delta = 1; delta < 100000; delta = delta * 3 + 1) {
            LqTime deadline = c.now_ps + delta;
            uint64_t budget = lq_clock_budget(&c, deadline);
            if (budget) CHECK(lq_clock_edge(&c, budget, &edge) && edge <= deadline);
            CHECK(lq_clock_edge(&c, budget + 1, &edge) && edge > deadline);
        }
    }
}
typedef struct Recorder { unsigned ids[1024], count; LqTime times[1024]; } Recorder;
typedef struct Payload { Recorder *r; unsigned id; } Payload;
static void record(LqEvents *q, LqEvent *e, void *opaque) {
    Payload *p = opaque;
    CHECK(e->owner == NULL && e->index == UINT32_MAX);
    if (p->r->count < 1024) {
        unsigned at = p->r->count++;
        p->r->ids[at] = p->id; p->r->times[at] = q->now;
    }
}
static void again(LqEvents *q, LqEvent *e, void *opaque) {
    unsigned *n = opaque;
    ++*n;
    CHECK(lq_events_run(q, q->now, 1, NULL) == LQ_EVENT_ARGUMENT);
    CHECK(lq_events_schedule(q, e, q->now, 0) == LQ_EVENT_OK);
}
static void queue_cases(void) {
    LqEvent *slots[4], *other_slots[4], events[5];
    LqEvents q, other;
    Recorder r = {0};
    Payload p[5];
    CHECK(lq_events_init(&q, slots, 4, 0) && lq_events_init(&other, other_slots, 4, 0));
    for (unsigned i = 0; i < 5; ++i) { p[i].r = &r; p[i].id = i; lq_event_init(&events[i], record, &p[i]); }
    CHECK(lq_events_schedule(&q, &events[0], 30, 1) == LQ_EVENT_OK);
    CHECK(lq_events_schedule(&q, &events[1], 20, 3) == LQ_EVENT_OK);
    CHECK(lq_events_schedule(&q, &events[2], 20, 1) == LQ_EVENT_OK);
    CHECK(lq_events_schedule(&q, &events[3], 20, 1) == LQ_EVENT_OK);
    CHECK(lq_events_schedule(&q, &events[4], 1, 0) == LQ_EVENT_FULL && events[4].owner == NULL);
    CHECK(lq_events_schedule(&other, &events[0], 1, 0) == LQ_EVENT_ARGUMENT);
    CHECK(!lq_events_cancel(&other, &events[0]));
    CHECK(lq_events_next(&q) == 20);
    CHECK(lq_events_run(&q, 20, 10, NULL) == LQ_EVENT_OK);
    CHECK(r.count == 3 && r.ids[0] == 2 && r.ids[1] == 3 && r.ids[2] == 1 && q.now == 20);
    CHECK(lq_events_schedule(&q, &events[0], 19, 0) == LQ_EVENT_ARGUMENT && events[0].at == 30);
    CHECK(lq_events_schedule(&q, &events[0], 21, 0) == LQ_EVENT_OK && q.count == 1);
    CHECK(lq_events_cancel(&q, &events[0]) && !lq_events_cancel(&q, &events[0]));
    CHECK(lq_events_next(&q) == LQ_TIME_NEVER);
    q.sequence = UINT64_MAX;
    CHECK(lq_events_schedule(&q, &events[0], 30, 0) == LQ_EVENT_ORDER_EXHAUSTED && events[0].owner == NULL);
    unsigned count = 0;
    q.sequence = 0;
    lq_event_init(&events[0], again, &count);
    CHECK(lq_events_schedule(&q, &events[0], 30, 0) == LQ_EVENT_OK);
    size_t fired = 0;
    CHECK(lq_events_run(&q, 50, 20, &fired) == LQ_EVENT_LIMIT && fired == 20 && count == 20 && q.now == 30);
    lq_events_cancel_all(&q);
    CHECK(events[0].owner == NULL && q.count == 0);
}
// A linear reference model independent of the heap implementation.
static void queue_differential(void) {
    enum { N = 64 };
    LqEvent events[N], *slots[N];
    LqEvents q;
    Payload payload[N];
    Recorder r = {0};
    struct Oracle { bool active; LqTime at; uint32_t priority; uint64_t sequence; } oracle[N] = {{0}};
    CHECK(lq_events_init(&q, slots, N, 0));
    for (unsigned i = 0; i < N; ++i) {
        payload[i].r = &r; payload[i].id = i;
        lq_event_init(&events[i], record, &payload[i]);
    }
    uint32_t random = 781;
    uint64_t sequence = 0;
    for (unsigned turn = 0; turn < 20000; ++turn) {
        random = random * 1664525u + 1013904223u;
        unsigned id = (random >> 10) % N;
        if (random & 1) {
            LqTime at = q.now + (random >> 18) % 33;
            uint32_t priority = (random >> 15) % 4;
            CHECK(lq_events_schedule(&q, &events[id], at, priority) == LQ_EVENT_OK);
            oracle[id].active = true; oracle[id].at = at; oracle[id].priority = priority; oracle[id].sequence = sequence++;
        } else {
            CHECK(lq_events_cancel(&q, &events[id]) == oracle[id].active);
            oracle[id].active = false;
        }
        if (turn % 17 == 0) {
            LqTime deadline = q.now + 7;
            unsigned expected[N], count = 0;
            for (;;) {
                int best = -1;
                for (unsigned i = 0; i < N; ++i) {
                    if (!oracle[i].active || oracle[i].at > deadline) continue;
                    if (best < 0 || oracle[i].at < oracle[best].at || (oracle[i].at == oracle[best].at &&
                        (oracle[i].priority < oracle[best].priority || (oracle[i].priority == oracle[best].priority &&
                         oracle[i].sequence < oracle[best].sequence)))) best = (int)i;
                }
                if (best < 0) break;
                expected[count++] = (unsigned)best;
                oracle[best].active = false;
            }
            r.count = 0;
            CHECK(lq_events_run(&q, deadline, N, NULL) == LQ_EVENT_OK && r.count == count);
            for (unsigned i = 0; i < count && i < r.count; ++i) CHECK(expected[i] == r.ids[i]);
        }
        LqTime next = LQ_TIME_NEVER;
        for (unsigned i = 0; i < N; ++i) if (oracle[i].active && oracle[i].at < next) next = oracle[i].at;
        CHECK(lq_events_next(&q) == next);
        for (unsigned i = 0; i < q.count; ++i) CHECK(q.heap[i]->index == i && q.heap[i]->owner == &q);
    }
    lq_events_cancel_all(&q);
}
typedef struct ReservedPayload { LqEvent other; unsigned calls; } ReservedPayload;
static void reserved_tick(LqEvents *q, LqEvent *e, void *opaque) {
    ReservedPayload *p = opaque;
    ++p->calls;
    CHECK(q->reserved == 1 && e->owner == NULL && e->reservation == q);
    CHECK(lq_events_schedule(q, &p->other, q->now, 0) == LQ_EVENT_FULL);
    if (p->calls < 3) CHECK(lq_events_schedule(q, e, q->now + 1, 0) == LQ_EVENT_OK);
}
static void reservation_cases(void) {
    LqEvents q, foreign;
    LqEvent *slots[1], *other_slots[1], event;
    ReservedPayload p = {0}; Recorder recorder = {0}; Payload other = {&recorder, 9};
    CHECK(lq_events_init(&q, slots, 1, 0) && lq_events_init(&foreign, other_slots, 1, 0));
    lq_event_init(&event, reserved_tick, &p); lq_event_init(&p.other, record, &other);
    CHECK(lq_events_reserve(&q, &event) == LQ_EVENT_OK && q.count == 0 && q.reserved == 1);
    CHECK(lq_events_next(&q) == LQ_TIME_NEVER);
    CHECK(lq_events_reserve(&q, &event) == LQ_EVENT_OK && q.reserved == 1);
    CHECK(lq_events_reserve(&foreign, &event) == LQ_EVENT_ARGUMENT);
    CHECK(lq_events_schedule(&foreign, &event, 1, 0) == LQ_EVENT_ARGUMENT);
    CHECK(lq_events_schedule(&q, &p.other, 1, 0) == LQ_EVENT_FULL);
    CHECK(lq_events_schedule(&q, &event, 1, 0) == LQ_EVENT_OK && q.reserved == 0);
    size_t fired = 0;
    CHECK(lq_events_run(&q, 10, 10, &fired) == LQ_EVENT_OK && fired == 3 && p.calls == 3);
    CHECK(q.count == 0 && q.reserved == 1 && lq_events_next(&q) == LQ_TIME_NEVER);
    CHECK(!lq_events_release(&foreign, &event) && lq_events_release(&q, &event));
    CHECK(q.reserved == 0 && !lq_events_release(&q, &event));
    CHECK(lq_events_schedule(&q, &p.other, 11, 0) == LQ_EVENT_OK);
    CHECK(lq_events_reserve(&q, &event) == LQ_EVENT_FULL);
    CHECK(lq_events_reserve(&q, &p.other) == LQ_EVENT_OK && q.reserved == 0);
    CHECK(lq_events_release(&q, &p.other) && p.other.owner == &q);
    CHECK(lq_events_cancel(&q, &p.other) && q.reserved == 0);
    CHECK(lq_events_reserve(&q, &event) == LQ_EVENT_OK);
    CHECK(lq_events_schedule(&q, &event, 12, 0) == LQ_EVENT_OK);
    lq_events_cancel_all(&q);
    CHECK(q.count == 0 && q.reserved == 1 && event.reservation == &q);
    CHECK(lq_events_release(&q, &event) && q.reserved == 0);
}
static void stop_event(LqEvents *q, LqEvent *e, void *opaque) {
    (void)e; (void)opaque;
    CHECK(lq_events_stop(q));
}
static void stop_cases(void) {
    LqEvents q; LqEvent *slots[2], a, b; Recorder r = {0}; Payload p = {&r, 7};
    CHECK(lq_events_init(&q, slots, 2, 0));
    CHECK(!lq_events_stop(&q) && !lq_events_stop(NULL));
    lq_event_init(&a, stop_event, NULL); lq_event_init(&b, record, &p);
    CHECK(lq_events_schedule(&q, &a, 5, 0) == LQ_EVENT_OK);
    CHECK(lq_events_schedule(&q, &b, 6, 0) == LQ_EVENT_OK);
    size_t fired = 0;
    CHECK(lq_events_run(&q, 10, 10, &fired) == LQ_EVENT_STOPPED && fired == 1);
    CHECK(q.now == 5 && !q.running && b.owner == &q && r.count == 0);
    CHECK(lq_events_run(&q, 10, 10, &fired) == LQ_EVENT_OK && fired == 1);
    CHECK(q.now == 10 && r.count == 1 && r.times[0] == 6);
}
int main(void) {
    clocks(); queue_cases(); queue_differential(); reservation_cases(); stop_cases();
    printf("time/events: %d failures\n", failures);
    return failures ? 1 : 0;
}
