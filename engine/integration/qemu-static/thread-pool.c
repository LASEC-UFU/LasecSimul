/* Host job pool with owned FIFO queues and joinable workers.
 * New implementation; QEMU AIO/coroutine APIs remain transitional dependencies.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "block/thread-pool.h"
#include "qemu/main-loop.h"
#include "qemu/coroutine.h"
#include "qemu/defer-call.h"

typedef enum LqJobState { LQ_JOB_QUEUED, LQ_JOB_RUNNING, LQ_JOB_DONE } LqJobState;
typedef struct LqHostJob {
    BlockAIOCB aio;
    ThreadPool *pool;
    ThreadPoolFunc *function;
    void *argument;
    struct LqHostJob *next;
    LqJobState state;
    int result;
} LqHostJob;
typedef struct LqHostWorker {
    QemuThread thread;
    ThreadPool *pool;
    struct LqHostWorker *next;
    bool finished;
} LqHostWorker;
struct ThreadPool {
    AioContext *context;
    QEMUBH *completion;
    QemuMutex mutex;
    QemuCond ready;
    LqHostJob *queued, *queue_tail, *done, *done_tail;
    LqHostWorker *workers;
    unsigned live, idle, minimum, maximum, outstanding;
    bool stopping;
};

/* Caller holds pool->mutex. Completion notification publishes the whole
 * result before the context thread removes the job from this queue. */
static void lq_host_done(ThreadPool *pool, LqHostJob *job, int result)
{
    job->state = LQ_JOB_DONE;
    job->result = result;
    job->next = NULL;
    if (pool->done_tail) pool->done_tail->next = job; else pool->done = job;
    pool->done_tail = job;
    qemu_bh_schedule(pool->completion);
}
static void *lq_host_worker(void *opaque)
{
    LqHostWorker *worker = opaque;
    ThreadPool *pool = worker->pool;
    qemu_mutex_lock(&pool->mutex);
    for (;;) {
        if (pool->stopping || pool->live > pool->maximum) break;
        if (!pool->queued) {
            ++pool->idle;
            bool expired = !qemu_cond_timedwait(&pool->ready, &pool->mutex, 10000);
            --pool->idle;
            if (expired && !pool->queued && pool->live > pool->minimum) break;
            continue;
        }
        LqHostJob *job = pool->queued;
        pool->queued = job->next;
        if (!pool->queued) pool->queue_tail = NULL;
        job->next = NULL;
        job->state = LQ_JOB_RUNNING;
        qemu_mutex_unlock(&pool->mutex);
        int result = job->function(job->argument);
        qemu_mutex_lock(&pool->mutex);
        lq_host_done(pool, job, result);
    }
    --pool->live;
    worker->finished = true;
    qemu_mutex_unlock(&pool->mutex);
    return NULL;
}
static void lq_host_spawn(ThreadPool *pool)
{
    /* Reap retired joinable handles before growing again. */
    LqHostWorker **link = &pool->workers;
    while (*link) {
        LqHostWorker *retired = *link;
        if (!retired->finished) { link = &retired->next; continue; }
        *link = retired->next;
        qemu_thread_join(&retired->thread);
        g_free(retired);
    }
    LqHostWorker *worker = g_new0(LqHostWorker, 1);
    worker->pool = pool;
    worker->next = pool->workers;
    pool->workers = worker;
    ++pool->live;
    qemu_thread_create(&worker->thread, "lqemu-host-work", lq_host_worker, worker, QEMU_THREAD_JOINABLE);
}
static void lq_host_complete(void *opaque)
{
    ThreadPool *pool = opaque;
    defer_call_begin();
    for (;;) {
        qemu_mutex_lock(&pool->mutex);
        LqHostJob *job = pool->done;
        if (!job) { qemu_mutex_unlock(&pool->mutex); break; }
        pool->done = job->next;
        if (!pool->done) pool->done_tail = NULL;
        --pool->outstanding;
        qemu_mutex_unlock(&pool->mutex);
        /* A callback can reenter aio_poll waiting for another completion. */
        qemu_bh_schedule(pool->completion);
        if (job->aio.cb) job->aio.cb(job->aio.opaque, job->result);
        qemu_aio_unref(job);
    }
    defer_call_end();
}
static void lq_host_cancel(BlockAIOCB *aio)
{
    LqHostJob *job = (LqHostJob *)aio;
    ThreadPool *pool = job->pool;
    qemu_mutex_lock(&pool->mutex);
    if (job->state == LQ_JOB_QUEUED) {
        LqHostJob **link = &pool->queued, *previous = NULL;
        while (*link != job) { previous = *link; link = &(*link)->next; }
        *link = job->next;
        if (pool->queue_tail == job) pool->queue_tail = previous;
        lq_host_done(pool, job, -ECANCELED);
    }
    qemu_mutex_unlock(&pool->mutex);
}
static const AIOCBInfo lq_host_job_info = {
    .aiocb_size = sizeof(LqHostJob), .cancel_async = lq_host_cancel,
};
BlockAIOCB *thread_pool_submit_aio(ThreadPoolFunc *function, void *argument,
                                  BlockCompletionFunc *callback, void *opaque)
{
    ThreadPool *pool = aio_get_thread_pool(qemu_get_current_aio_context());
    LqHostJob *job = qemu_aio_get(&lq_host_job_info, NULL, callback, opaque);
    job->pool = pool;
    job->function = function;
    job->argument = argument;
    job->state = LQ_JOB_QUEUED;
    job->next = NULL;
    qemu_mutex_lock(&pool->mutex);
    assert(!pool->stopping && function);
    ++pool->outstanding;
    if (pool->queue_tail) pool->queue_tail->next = job; else pool->queued = job;
    pool->queue_tail = job;
    if (!pool->idle && pool->live < pool->maximum) lq_host_spawn(pool);
    qemu_cond_signal(&pool->ready);
    qemu_mutex_unlock(&pool->mutex);
    return &job->aio;
}
typedef struct LqHostAwait { Coroutine *coroutine; int result; bool done; } LqHostAwait;
static void lq_host_resume(void *opaque, int result)
{
    LqHostAwait *await = opaque;
    await->result = result;
    await->done = true;
    aio_co_wake(await->coroutine);
}
int coroutine_fn thread_pool_submit_co(ThreadPoolFunc *function, void *argument)
{
    LqHostAwait await = { .coroutine = qemu_coroutine_self() };
    thread_pool_submit_aio(function, argument, lq_host_resume, &await);
    while (!await.done) qemu_coroutine_yield();
    return await.result;
}
void thread_pool_submit(ThreadPoolFunc *function, void *argument)
{
    thread_pool_submit_aio(function, argument, NULL, NULL);
}
void thread_pool_update_params(ThreadPool *pool, AioContext *context)
{
    assert(context == pool->context && context->thread_pool_min >= 0 &&
           context->thread_pool_max > 0 && context->thread_pool_min <= context->thread_pool_max);
    qemu_mutex_lock(&pool->mutex);
    pool->minimum = context->thread_pool_min;
    pool->maximum = context->thread_pool_max;
    while (pool->live < pool->minimum) lq_host_spawn(pool);
    if (pool->queued && !pool->live) lq_host_spawn(pool);
    qemu_cond_broadcast(&pool->ready);
    qemu_mutex_unlock(&pool->mutex);
}
ThreadPool *thread_pool_new(AioContext *context)
{
    ThreadPool *pool = g_new0(ThreadPool, 1);
    pool->context = context ? context : qemu_get_aio_context();
    qemu_mutex_init(&pool->mutex);
    qemu_cond_init(&pool->ready);
    pool->completion = aio_bh_new(pool->context, lq_host_complete, pool);
    thread_pool_update_params(pool, pool->context);
    return pool;
}
void thread_pool_free(ThreadPool *pool)
{
    if (!pool) return;
    qemu_mutex_lock(&pool->mutex);
    assert(!pool->outstanding && !pool->queued && !pool->done);
    pool->stopping = true;
    qemu_cond_broadcast(&pool->ready);
    qemu_mutex_unlock(&pool->mutex);
    while (pool->workers) {
        LqHostWorker *worker = pool->workers;
        pool->workers = worker->next;
        qemu_thread_join(&worker->thread);
        g_free(worker);
    }
    qemu_bh_delete(pool->completion);
    qemu_cond_destroy(&pool->ready);
    qemu_mutex_destroy(&pool->mutex);
    g_free(pool);
}
