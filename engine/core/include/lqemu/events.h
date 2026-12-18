/* Intrusive event queue, owned by one MCU thread. No allocation or locks.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_EVENTS_H
#define LQEMU_EVENTS_H
#include "lqemu/time.h"
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct LqEvent LqEvent;
typedef struct LqEvents LqEvents;
typedef void (*LqEventCallback)(LqEvents *, LqEvent *, void *opaque);
struct LqEvent {
    LqTime at;
    uint64_t sequence;
    uint32_t priority, index;
    LqEvents *owner;
    LqEventCallback callback;
    void *opaque;
};
struct LqEvents {
    LqEvent **heap;
    uint32_t count, capacity;
    LqTime now;
    uint64_t sequence;
    bool running;
};
typedef enum LqEventStatus {
    LQ_EVENT_OK, LQ_EVENT_ARGUMENT, LQ_EVENT_FULL, LQ_EVENT_ORDER_EXHAUSTED, LQ_EVENT_LIMIT
} LqEventStatus;

void lq_event_init(LqEvent *, LqEventCallback, void *opaque);
bool lq_events_init(LqEvents *, LqEvent **storage, uint32_t capacity, LqTime origin);
/* Ordering: (time, domain priority, scheduling sequence). Rescheduling gets a
 * fresh sequence. Foreign events, past times and overflows leave state intact. */
LqEventStatus lq_events_schedule(LqEvents *, LqEvent *, LqTime at, uint32_t priority);
bool lq_events_cancel(LqEvents *, LqEvent *);
void lq_events_cancel_all(LqEvents *);
LqTime lq_events_next(const LqEvents *);
/* Callbacks are detached before invocation and may reschedule themselves. A
 * callback cannot recursively run the queue. The firing limit bounds zero-time
 * loops. On LIMIT, now stays at the last fired event, not at the deadline. */
LqEventStatus lq_events_run(LqEvents *, LqTime deadline, size_t limit, size_t *fired);
#ifdef __cplusplus
}
#endif
#endif
