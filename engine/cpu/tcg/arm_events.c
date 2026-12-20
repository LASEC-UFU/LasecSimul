/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "hw/core/cpu.h"
#include "qemu/main-loop.h"
#include "sysemu/cpu-timers.h"
#include "sysemu/replay.h"
#include "arm_events.h"

static LqEventStatus dispatch(LqEvents *q, LqTime edge, size_t limit, size_t *fired)
{
    bql_lock();
    LqEventStatus status = lq_events_run(q, edge, limit, fired);
    bql_unlock();
    return status;
}
int lq_tcg_arm_run_events(LqTcgArmRunner *runner, LqEvents *q, LqClock *clock,
                         uint64_t limit, size_t event_limit,
                         int (*execute)(CPUState *), LqTcgArmEventResult *out)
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
    answer.queue_status = dispatch(q, edge, event_limit, &answer.fired);
    if (answer.queue_status != LQ_EVENT_OK) {*out = answer;return 0;}
    uint64_t bounded = MIN(limit, (uint64_t)cpu->icount_budget);
    LqTime next = lq_events_next(q);
    if (next != LQ_TIME_NEVER) bounded = MIN(bounded, lq_clock_cycles_to(clock, next));
    uint64_t representable = lq_clock_budget(clock, LQ_TIME_NEVER - 1);
    if (representable && !lq_clock_edge(clock, representable, &edge)) --representable;
    bounded = MIN(bounded, representable);
    /* Avoid a fallible overflow after native execution. Native IO also refuses
     * a local counter overflow, but callbacks above have already run. */
    bounded = MIN(bounded, UINT64_MAX - io->cycles);
    answer.limit = bounded;
    answer.time_exhausted = limit && cpu->icount_budget && !representable;
    answer.counter_exhausted = limit && cpu->icount_budget && io->cycles == UINT64_MAX;
    if (answer.time_exhausted || answer.counter_exhausted) {*out = answer;return 0;}
    int status = lq_tcg_arm_run_resolved(runner, bounded, execute, &answer.run);
    /* All native context/counter checks were preflighted before dispatch.
     * Event callbacks must preserve that execution context and clock rate. */
    if (status < 0) g_error("ARM event callback changed the prepared execution context");
    answer.ran = true;
    g_assert(answer.run.result.cycles <= bounded);
    if (!lq_clock_advance(clock, answer.run.result.cycles) ||
        !lq_clock_edge(clock, 0, &edge)) g_error("ARM event clock overflow after bounded execution");
    if (!status) {
        size_t fired = 0;
        answer.queue_status = dispatch(q, edge, event_limit - answer.fired, &fired);
        answer.fired += fired;
    }
    *out = answer;
    return status;
}
