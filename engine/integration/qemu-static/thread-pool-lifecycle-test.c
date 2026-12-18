/* Real AIO lifecycle and resource-bound tests of the owned pool.
 * Include the implementation solely to observe worker counts under its lock;
 * no test hooks or shorter retirement delays enter the production binary.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "thread-pool.c"
#include "qapi/error.h"
#ifdef _WIN32
#include <windows.h>
#endif
typedef struct LqPoolProbe {
    QemuEvent gate;
    QemuThread owner;
    int active, peak, worked, completed;
    bool block, nested;
    AioContext *context;
    unsigned expected;
} LqPoolProbe;
static unsigned live_workers(ThreadPool *pool)
{
    qemu_mutex_lock(&pool->mutex);
    unsigned live = pool->live;
    qemu_mutex_unlock(&pool->mutex);
    return live;
}
static void expect_workers(ThreadPool *pool, unsigned expected, int timeout_ms)
{
    int64_t deadline = g_get_monotonic_time() + timeout_ms * INT64_C(1000);
    while (live_workers(pool) != expected && g_get_monotonic_time() < deadline) g_usleep(1000);
    g_assert_cmpuint(live_workers(pool), ==, expected);
}
static int probe_job(void *opaque)
{
    LqPoolProbe *probe = opaque;
    g_assert(!qemu_thread_is_self(&probe->owner));
    int active = qatomic_fetch_inc(&probe->active) + 1;
    for (;;) {
        int previous = qatomic_read(&probe->peak);
        if (previous >= active || qatomic_cmpxchg(&probe->peak, previous, active) == previous) break;
    }
    if (probe->block) qemu_event_wait(&probe->gate);
    qatomic_fetch_dec(&probe->active);
    qatomic_fetch_inc(&probe->worked);
    return -137;
}
static void probe_complete(void *opaque, int result)
{
    LqPoolProbe *probe = opaque;
    g_assert(qemu_thread_is_self(&probe->owner));
    g_assert_cmpint(result, ==, -137);
    ++probe->completed;
    if (probe->nested && probe->completed == 1)
        while (probe->completed < probe->expected) aio_poll(probe->context, true);
}
static void submit_batch(LqPoolProbe *probe, unsigned count)
{
    probe->expected = count;
    for (unsigned i = 0; i < count; ++i) thread_pool_submit_aio(probe_job, probe, probe_complete, probe);
}
static void complete_batch(LqPoolProbe *probe)
{
    while (probe->completed < probe->expected) aio_poll(probe->context, true);
    g_assert_cmpint(probe->worked, ==, probe->expected);
    g_assert_cmpint(probe->active, ==, 0);
}
static void parameters(ThreadPool *pool, unsigned minimum, unsigned maximum)
{
    pool->context->thread_pool_min = minimum;
    pool->context->thread_pool_max = maximum;
    thread_pool_update_params(pool, pool->context);
}
static unsigned retained_workers(ThreadPool *pool)
{
    unsigned count = 0;
    qemu_mutex_lock(&pool->mutex);
    for (LqHostWorker *worker = pool->workers; worker; worker = worker->next) ++count;
    qemu_mutex_unlock(&pool->mutex);
    return count;
}
int main(void)
{
    qemu_init_main_loop(&error_abort);
    AioContext *context = qemu_get_current_aio_context();
    g_assert(context->thread_pool == NULL);
#ifdef _WIN32
    DWORD before, warmed, after;
    g_assert(GetProcessHandleCount(GetCurrentProcess(), &before));
#endif
    ThreadPool *pool = aio_get_thread_pool(context);
    parameters(pool, 2, 2);
    expect_workers(pool, 2, 2000);
    LqPoolProbe probe = { .context = context, .block = true };
    qemu_thread_get_self(&probe.owner);
    qemu_event_init(&probe.gate, false);
    submit_batch(&probe, 24);
    int64_t deadline = g_get_monotonic_time() + 2000000;
    while (qatomic_read(&probe.active) != 2 && g_get_monotonic_time() < deadline) g_usleep(1000);
    g_assert_cmpint(qatomic_read(&probe.active), ==, 2);
    g_assert_cmpint(qatomic_read(&probe.peak), ==, 2);
    parameters(pool, 0, 1);
    qemu_event_set(&probe.gate);
    complete_batch(&probe);
    expect_workers(pool, 1, 2000);
    puts("ok limits: min/max and shrink with queued/running jobs");
    expect_workers(pool, 0, 13000); /* exercise the real 10-second idle retirement */
    g_assert_cmpuint(retained_workers(pool), >, 0);
    parameters(pool, 3, 3);
    expect_workers(pool, 3, 2000);
    g_assert_cmpuint(retained_workers(pool), ==, 3);
    puts("ok retirement: real idle timeout, regrowth and retired-handle reaping");
    qemu_event_destroy(&probe.gate);
    probe = (LqPoolProbe){ .context = context, .nested = true };
    qemu_thread_get_self(&probe.owner);
    submit_batch(&probe, 40);
    complete_batch(&probe);
    puts("ok callbacks: nested aio_poll, error result and owner-thread delivery");
    context->thread_pool = NULL;
    thread_pool_free(pool);
    aio_poll(context, false);
#ifdef _WIN32
    g_assert(GetProcessHandleCount(GetCurrentProcess(), &warmed));
#endif
    for (unsigned round = 0; round < 20; ++round) {
        pool = aio_get_thread_pool(context);
        parameters(pool, 2, 2);
        probe = (LqPoolProbe){ .context = context };
        qemu_thread_get_self(&probe.owner);
        submit_batch(&probe, 16);
        complete_batch(&probe);
        context->thread_pool = NULL;
        thread_pool_free(pool);
        aio_poll(context, false);
#ifdef _WIN32
        g_assert(GetProcessHandleCount(GetCurrentProcess(), &after));
        g_assert_cmpuint(after, <=, warmed);
        printf("pool teardown round=%u handles=%lu\n", round, after);
#endif
    }
#ifdef _WIN32
    g_assert(GetProcessHandleCount(GetCurrentProcess(), &after));
    g_assert_cmpuint(after, <=, warmed);
    printf("ok teardown: 21 pool lifetimes; process handles before=%lu warmed=%lu after=%lu\n", before, warmed, after);
#else
    puts("ok teardown: 21 pool lifetimes; handle-count check Windows only");
#endif
    return 0;
}
