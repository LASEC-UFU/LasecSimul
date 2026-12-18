/* Transitional host-I/O API for the Windows LQEMU library.
 * Independent declarations and context layout; no original AIO header included.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_HOST_AIO_H
#define LQEMU_HOST_AIO_H
#ifndef _WIN32
#error "This host-I/O compatibility layout is currently validated for Windows only"
#endif
#include <glib.h>
#include "qemu/typedefs.h"
#include "qemu/coroutine-core.h"
#include "qemu/queue.h"
#include "qemu/event_notifier.h"
#include "qemu/lockcnt.h"
#include "qemu/thread.h"
#include "qemu/timer.h"
#include "block/graph-lock.h"
#include "hw/qdev-core.h"

typedef void BlockCompletionFunc(void *, int);
typedef struct BlockAIOCB BlockAIOCB;
typedef struct AIOCBInfo {
    void (*cancel_async)(BlockAIOCB *);
    size_t aiocb_size;
} AIOCBInfo;
struct BlockAIOCB {
    const AIOCBInfo *aiocb_info;
    BlockDriverState *bs;
    BlockCompletionFunc *cb;
    void *opaque;
    int refcnt;
};
void *qemu_aio_get(const AIOCBInfo *, BlockDriverState *, BlockCompletionFunc *, void *);
void qemu_aio_ref(void *);
void qemu_aio_unref(void *);

typedef void IOHandler(void *);
typedef void QEMUBHFunc(void *);
typedef bool AioPollFn(void *);
typedef struct AioHandler AioHandler;
typedef QLIST_HEAD(, AioHandler) AioHandlerList;
typedef QSLIST_HEAD(, QEMUBH) BHList;
typedef struct BHListSlice {
    BHList bh_list;
    QSIMPLEQ_ENTRY(BHListSlice) next;
} BHListSlice;
struct ThreadPool;

/* GSource must be first: GLib owns this allocation. The remaining fields are
 * private to the statically linked build and all consumers must be rebuilt.
 * This is not the former QEMU context ABI and is not a Core/DLL ABI surface. */
struct AioContext {
    GSource source;
    QemuLockCnt list_lock;
    AioHandlerList aio_handlers;
    EventNotifier notifier;
    uint32_t notify_me;
    bool notified;
    QEMUTimerListGroup tlg;
    QemuRecMutex lock;
    BdrvGraphRWlock *bdrv_graph;
    BHList bh_list;
    QSIMPLEQ_HEAD(, BHListSlice) bh_slice_list;
    QSLIST_HEAD(, Coroutine) scheduled_coroutines;
    QEMUBH *co_schedule_bh;
    struct ThreadPool *thread_pool;
    int thread_pool_min, thread_pool_max;
    /* Retained configuration storage consumed by async.c/iothread, while
     * busy polling and batching are unavailable in the Windows adapter. */
    int64_t poll_ns, poll_max_ns, poll_grow, poll_shrink, aio_max_batch;
};

AioContext *aio_context_new(Error **);
void aio_context_ref(AioContext *);
void aio_context_unref(AioContext *);
void aio_context_setup(AioContext *);
void aio_context_destroy(AioContext *);
void aio_context_use_g_source(AioContext *);
GSource *aio_get_g_source(AioContext *);
AioContext *qemu_get_current_aio_context(void);
void qemu_set_current_aio_context(AioContext *);
void aio_notify(AioContext *);
void aio_notify_accept(AioContext *);
bool aio_prepare(AioContext *);
bool aio_pending(AioContext *);
void aio_dispatch(AioContext *);
bool no_coroutine_fn aio_poll(AioContext *, bool blocking);
int64_t aio_compute_timeout(AioContext *);

QEMUBH *aio_bh_new_full(AioContext *, QEMUBHFunc *, void *, const char *, MemReentrancyGuard *);
void aio_bh_schedule_oneshot_full(AioContext *, QEMUBHFunc *, void *, const char *);
#define aio_bh_new(context, callback, opaque) \
    aio_bh_new_full((context), (callback), (opaque), #callback, NULL)
#define aio_bh_new_guarded(context, callback, opaque, guard) \
    aio_bh_new_full((context), (callback), (opaque), #callback, (guard))
#define aio_bh_schedule_oneshot(context, callback, opaque) \
    aio_bh_schedule_oneshot_full((context), (callback), (opaque), #callback)
int aio_bh_poll(AioContext *);
void aio_bh_call(QEMUBH *);
void qemu_bh_schedule(QEMUBH *);
void qemu_bh_cancel(QEMUBH *);
void qemu_bh_delete(QEMUBH *);

void aio_set_fd_handler(AioContext *, int fd, IOHandler *, IOHandler *, AioPollFn *, IOHandler *, void *);
void aio_set_event_notifier(AioContext *, EventNotifier *, EventNotifierHandler *, AioPollFn *, EventNotifierHandler *);
void aio_set_event_notifier_poll(AioContext *, EventNotifier *, EventNotifierHandler *, EventNotifierHandler *);
struct ThreadPool *aio_get_thread_pool(AioContext *);
void aio_context_set_thread_pool_params(AioContext *, int64_t minimum, int64_t maximum, Error **);
void aio_context_set_poll_params(AioContext *, int64_t maximum, int64_t grow, int64_t shrink, Error **);
void aio_context_set_aio_params(AioContext *, int64_t maximum_batch);

void aio_co_schedule(AioContext *, Coroutine *);
void coroutine_fn aio_co_reschedule_self(AioContext *);
void aio_co_wake(Coroutine *);
void aio_co_enter(AioContext *, Coroutine *);

static inline QEMUTimer *aio_timer_new_with_attrs(AioContext *context, QEMUClockType clock,
                                                 int scale, int attributes, QEMUTimerCB *callback, void *opaque)
{
    return timer_new_full(&context->tlg, clock, scale, attributes, callback, opaque);
}
static inline QEMUTimer *aio_timer_new(AioContext *context, QEMUClockType clock,
                                      int scale, QEMUTimerCB *callback, void *opaque)
{
    return aio_timer_new_with_attrs(context, clock, scale, 0, callback, opaque);
}
static inline void aio_timer_init_with_attrs(AioContext *context, QEMUTimer *timer, QEMUClockType clock,
                                             int scale, int attributes, QEMUTimerCB *callback, void *opaque)
{
    timer_init_full(timer, &context->tlg, clock, scale, attributes, callback, opaque);
}
static inline void aio_timer_init(AioContext *context, QEMUTimer *timer, QEMUClockType clock,
                                  int scale, QEMUTimerCB *callback, void *opaque)
{
    aio_timer_init_with_attrs(context, timer, clock, scale, 0, callback, opaque);
}
#endif
