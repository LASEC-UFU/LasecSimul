/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "target/arm/cpu.h"
#include "qemu/main-loop.h"
#include "sysemu/cpu-timers.h"
#include "sysemu/replay.h"
#include "clock_idle.h"
#include "arm_idle.h"
int lq_tcg_arm_idle_events(LqTcgArmRunner *runner, LqEvents *q, LqClock *clock,
                          size_t event_limit, LqTcgArmIdleResult *out)
{
    LqTcgHostIo *io = runner ? runner->io : NULL;
    CPUState *cpu = io ? io->cpu : NULL;
    LqTime edge;
    if (!cpu || !q || !q->heap || q->running || !clock || !out ||
        current_cpu != cpu || !qemu_cpu_is_self(cpu) || !bql_locked() ||
        qatomic_read(&cpu->running) || io->active || !cpu->halted || cpu->stop || cpu->stopped ||
        icount_enabled() != ICOUNT_PRECISE || replay_mode != REPLAY_MODE_NONE ||
        cpu->icount_budget < 0 || cpu->icount_extra < 0 ||
        (uint64_t)cpu->icount_budget != (uint64_t)cpu->neg.icount_decr.u16.low + cpu->icount_extra ||
        !lq_clock_edge(clock, 0, &edge) || q->now < 0 || q->now > edge) return -EINVAL;
    if (!object_dynamic_cast(OBJECT(cpu), TYPE_ARM_CPU) || ARM_CPU(cpu)->power_state != PSCI_ON) return -ENOTSUP;
    LqTcgArmIdleResult answer = {0};
    if (cpu_has_work(cpu)) {answer.wakeup = true;*out = answer;return 0;}
    LqTime next = lq_events_next(q);
    if (next == LQ_TIME_NEVER) {answer.no_event = true;*out = answer;return 0;}
    if (!event_limit) {answer.queue_status = LQ_EVENT_LIMIT;*out = answer;return 0;}
    if (next > edge) {
        LqClock after = *clock;
        uint64_t cycles = lq_clock_cycles_to(clock, next);
        if (cycles > UINT64_MAX - io->cycles || !lq_clock_advance(&after, cycles) ||
            !lq_clock_edge(&after, 0, &edge)) return -ERANGE;
        int status = lq_tcg_clock_idle(cpu, clock, &after, next, true);
        if (status) return status;
        *clock = after;io->cycles += cycles;
        answer.advanced = true;answer.idle_cycles = cycles;
        edge = next;
    }
    answer.queue_status = lq_events_run(q, edge, event_limit, &answer.fired);
    answer.wakeup = cpu_has_work(cpu);
    *out = answer;
    return 0;
}
