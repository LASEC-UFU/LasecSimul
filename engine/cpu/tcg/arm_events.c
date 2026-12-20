/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "hw/core/cpu.h"
#include "qemu/main-loop.h"
#include "sysemu/cpu-timers.h"
#include "sysemu/replay.h"
#include "arm_events.h"
#include "event_budget.h"

static LqEventStatus dispatch_locked(LqEvents *q, LqTime edge, size_t limit, size_t *fired,
                                     const LqTcgArmEventHooks *hooks)
{
    g_assert(bql_locked());
    return hooks && hooks->dispatch ? hooks->dispatch(hooks->opaque, q, edge, limit, fired) :
                                    lq_events_run(q, edge, limit, fired);
}
typedef struct Completion {
    LqEvents *queue;
    LqClock *clock;
    size_t event_limit;
    const LqTcgArmEventHooks *hooks;
    LqTcgArmEventResult *answer;
} Completion;
static void completed(void *opaque, CPUState *cpu, const LqRunResult *run, int status)
{
    Completion *c = opaque;
    LqClock after = *c->clock;
    LqTime edge;
    g_assert(bql_locked());
    if (c->hooks && c->hooks->refresh) {
        c->answer->clock_status = c->hooks->refresh(c->hooks->opaque, cpu, &after);
        if (!c->answer->clock_status && (!lq_clock_edge(&after, 0, &edge) ||
            lq_clock_compare(&after, c->clock) < 0 || edge < c->queue->now)) c->answer->clock_status = -ERANGE;
        if (c->answer->clock_status) return;
    } else if (!lq_clock_advance(&after, run->cycles) || !lq_clock_edge(&after, 0, &edge)) {
        g_error("ARM event clock overflow after bounded execution");
    }
    *c->clock = after;
    if (!status) {
        size_t fired = 0;
        c->answer->queue_status = dispatch_locked(c->queue, edge, c->event_limit - c->answer->fired, &fired, c->hooks);
        c->answer->fired += fired;
    }
}
int lq_tcg_arm_run_events_hooked(LqTcgArmRunner *runner, LqEvents *q, LqClock *clock,
                         uint64_t limit, size_t event_limit,
                         int (*execute)(CPUState *), const LqTcgArmEventHooks *hooks, LqTcgArmEventResult *out)
{
    LqTcgHostIo *io = runner ? runner->io : NULL;
    CPUState *cpu = io ? io->cpu : NULL;
    LqTime edge;
    if (!cpu || !q || !q->heap || q->running || !clock || !execute || !out ||
        current_cpu != cpu || !qemu_cpu_is_self(cpu) || bql_locked() ||
        qatomic_read(&cpu->running) || io->active ||
        icount_enabled() != ICOUNT_PRECISE || replay_mode != REPLAY_MODE_NONE ||
        cpu->icount_budget < 0 || cpu->icount_extra < 0 ||
        (uint64_t)cpu->icount_budget !=
        (uint64_t)cpu->neg.icount_decr.u16.low + cpu->icount_extra ||
        !lq_clock_edge(clock, 0, &edge) || q->now < 0 || q->now > edge) return -EINVAL;

    LqTcgArmEventResult answer = {0};
    bql_lock();
    if (hooks && hooks->prepare) {
        LqClock prepared = *clock;
        answer.clock_status = hooks->prepare(hooks->opaque, cpu, &prepared);
        if (!answer.clock_status && (!lq_clock_edge(&prepared, 0, &edge) ||
            edge < q->now)) answer.clock_status = -ERANGE;
        if (answer.clock_status) {bql_unlock();*out = answer;return 0;}
        *clock = prepared;
    }
    answer.queue_status = dispatch_locked(q, edge, event_limit, &answer.fired, hooks);
    bql_unlock();
    if (answer.queue_status != LQ_EVENT_OK) {*out = answer;return 0;}
    int64_t budget_start = hooks && hooks->budget_profile_us ? g_get_monotonic_time() : 0;
    uint64_t bounded = MIN(limit, (uint64_t)cpu->icount_budget);
    LqTime next = lq_events_next(q);
    if (next != LQ_TIME_NEVER) bounded = MIN(bounded, lq_clock_cycles_to(clock, next));
    uint64_t representable = lq_tcg_event_time_budget(clock, bounded);
    bounded = MIN(bounded, representable);
    /* Avoid a fallible overflow after native execution. Native IO also refuses
     * a local counter overflow, but callbacks above have already run. */
    bounded = MIN(bounded, UINT64_MAX - io->cycles);
    answer.limit = bounded;
    answer.time_exhausted = limit && cpu->icount_budget && !representable;
    answer.counter_exhausted = limit && cpu->icount_budget && io->cycles == UINT64_MAX;
    if (answer.time_exhausted || answer.counter_exhausted) {*out = answer;return 0;}
    if (hooks && hooks->budget_profile_us) *hooks->budget_profile_us += g_get_monotonic_time() - budget_start;
    Completion completion = {q, clock, event_limit, hooks, &answer};
    int status = lq_tcg_arm_run_resolved_complete(runner, bounded, execute, completed, &completion, &answer.run);
    /* All native context/counter checks were preflighted before dispatch.
     * Event callbacks must preserve that execution context and clock rate. */
    if (status < 0) g_error("ARM event callback changed the prepared execution context");
    answer.ran = true;
    g_assert(answer.run.result.cycles <= bounded);
    *out = answer;
    return status;
}
int lq_tcg_arm_run_events_sampled(LqTcgArmRunner *runner, LqEvents *q, LqClock *clock,
                         uint64_t limit, size_t event_limit, int (*execute)(CPUState *),
                         LqTcgArmClockRefresh refresh, void *opaque, LqTcgArmEventResult *out)
{
    LqTcgArmEventHooks hooks = {refresh, NULL, opaque};
    return lq_tcg_arm_run_events_hooked(runner, q, clock, limit, event_limit, execute, &hooks, out);
}
int lq_tcg_arm_run_events(LqTcgArmRunner *runner, LqEvents *q, LqClock *clock,
                         uint64_t limit, size_t event_limit,
                         int (*execute)(CPUState *), LqTcgArmEventResult *out)
{
    return lq_tcg_arm_run_events_sampled(runner, q, clock, limit, event_limit,
                                        execute, NULL, NULL, out);
}
