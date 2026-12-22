/* Appended after clock_capture.inc in the whole accepted icount unit.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "clock_idle.h"
static bool idle_legacy_ns(const LqClock *clock, double *out)
{
    /* 1 ps = 1/1000 ns: exact binary64 needs the factor 125 canceled.
     * Check the actual sum as well, including loss at large exponents. */
    if (clock->phase || clock->now_ps % 125) return false;
    int64_t whole = clock->now_ps / 1000, part = clock->now_ps % 1000;
    double base = (double)whole;
    if ((int64_t)base != whole) return false;
    double value = base + (double)part / 1000.0;
    if ((int64_t)value != whole || (value - base) * 1000.0 != part) return false;
    *out = value;
    return true;
}
static int clock_idle_transaction(CPUState *cpu, const LqClock *expected, const LqClock *after,
                                   LqTime global_ps, bool apply, bool native, bool retain_global)
{
    if (!expected || !after || !lq_tcg_capture_valid_clock(expected) ||
        !lq_tcg_capture_valid_clock(after) || global_ps < 0 || global_ps == LQ_TIME_NEVER ||
        expected->hz != after->hz || expected->period_num != after->period_num ||
        lq_clock_compare(after, expected) < 0 || after->now_ps < global_ps) return -EINVAL;
    LqTcgClockSample current;
    int status = lq_tcg_clock_capture(cpu, &current);
    if (status) return status;
    if (retain_global && current.mode != LQ_TCG_CLOCK_RATIONAL) return -ENOTSUP;
    if (!cpu->halted || cpu->stop || cpu->stopped || cpu_has_work(cpu)) return -EAGAIN;
    int64_t projected;
    if (__builtin_add_overflow(global_ps / 1000, current.bias_ns, &projected) || projected < 0 ||
        __builtin_add_overflow(after->now_ps / 1000, current.bias_ns, &projected) || projected < 0) return -ERANGE;
    int64_t target_ns = global_ps / 1000 + current.bias_ns;
    int64_t native_due = qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL, QEMU_TIMER_ATTR_ALL);
    if (native) {
        if (global_ps % 1000 || native_due < 0 || target_ns < current.reported_global_ns ||
            native_due != target_ns - current.reported_global_ns) return -EINVAL;
    } else if (native_due >= 0 && target_ns >= current.reported_global_ns &&
               native_due <= target_ns - current.reported_global_ns) return -EAGAIN;
    LqClock global = current.global;
    double own_ns = 0, global_ns = 0;
    if (current.mode == LQ_TCG_CLOCK_RATIONAL) {
        if (expected->hz != current.own.hz || expected->period_num != current.own.period_num ||
            lq_clock_compare(expected, &current.own)) return -EXDEV;
        global.now_ps = global_ps;global.phase = 0;
        if (lq_clock_compare(&global, &current.global) < 0) {
            if (!retain_global) return -ERANGE;
            global = current.global;
        }
    } else {
        double before;
        LqClock at = *expected;at.now_ps = global_ps;at.phase = 0;
        if ((double)expected->period_num / (double)expected->hz != current.legacy_period_ps ||
            !idle_legacy_ns(expected, &before) || before != current.legacy_own_ns ||
            !idle_legacy_ns(after, &own_ns) || !idle_legacy_ns(&at, &global_ns)) return -EXDEV;
        if (global_ns < current.legacy_global_ns) return -ERANGE;
    }
    LqClock boundary = *expected;
    if (!lq_clock_advance(&boundary, lq_clock_cycles_to(expected, global_ps)) ||
        lq_clock_compare(&boundary, after)) return -EINVAL;
    CPUState *other;
    CPU_FOREACH(other) {
        if (other == cpu || !icount_cpu_on_timeline(other)) continue;
        if (other->cpu_index < 0 || other->cpu_index >= ICOUNT_CPU_CLOCKS) return -ENOTSUP;
        if (current.mode == LQ_TCG_CLOCK_RATIONAL) {
            LqClock frontier = lq_clock_read(lq_cpu_clock_storage(other));
            if (lq_clock_compare(&frontier, &current.global) < 0) frontier = current.global;
            if (lq_clock_compare(&global, &frontier) > 0) return -EAGAIN;
        } else if (global_ns > MAX(*icount_cpu_clock(other), current.legacy_global_ns)) return -EAGAIN;
    }
    if (!apply) return 0;
    seqlock_write_lock(&timers_state.vm_clock_seqlock, &timers_state.vm_clock_lock);
    if (current.mode == LQ_TCG_CLOCK_RATIONAL) {
        lq_cpu_clock_store(cpu, after);
        lq_clock_store(&lq_global_clock, &global);
        icount_global_ns = lq_clock_projection(&global);
    } else {
        *icount_cpu_clock(cpu) = own_ns;
        icount_global_ns = global_ns;
    }
    seqlock_write_unlock(&timers_state.vm_clock_seqlock, &timers_state.vm_clock_lock);
    return 0;
}
int lq_tcg_clock_idle(CPUState *cpu, const LqClock *expected, const LqClock *after,
                      LqTime global_ps, bool apply)
{
    return clock_idle_transaction(cpu, expected, after, global_ps, apply, false, false);
}
int lq_tcg_clock_idle_native(CPUState *cpu, const LqClock *expected, const LqClock *after,
                             LqTime global_ps, bool apply)
{
    return clock_idle_transaction(cpu, expected, after, global_ps, apply, true, false);
}
int lq_tcg_clock_idle_retained(CPUState *cpu, const LqClock *expected, const LqClock *after,
                              LqTime global_ps, bool apply, bool native)
{
    return clock_idle_transaction(cpu, expected, after, global_ps, apply, native, true);
}
int lq_tcg_clock_join_completed(CPUState *cpu)
{
    LqTcgClockSample sample;int status=lq_tcg_clock_capture(cpu,&sample);if(status)return status;
    if(sample.mode!=LQ_TCG_CLOCK_RATIONAL)return -ENOTSUP;
    if(cpu->icount_budget || cpu->icount_extra || cpu->neg.icount_decr.u16.low)return -EBUSY;
    seqlock_write_lock(&timers_state.vm_clock_seqlock,&timers_state.vm_clock_lock);
    lq_icount_update_global();
    LqClock own=lq_clock_read(lq_cpu_clock_storage(cpu)),global=lq_clock_read(&lq_global_clock);
    if(lq_clock_compare(&own,&global)<0)lq_cpu_clock_store(cpu,&global);
    seqlock_write_unlock(&timers_state.vm_clock_seqlock,&timers_state.vm_clock_lock);
    return 0;
}
int lq_tcg_clock_begin_completed(CPUState *anchor)
{
    LqTcgClockSample sample;int status=lq_tcg_clock_capture(anchor,&sample);if(status)return status;
    if(sample.mode!=LQ_TCG_CLOCK_RATIONAL)return -ENOTSUP;
    LqClock frontier=sample.global;CPUState *cpu;
    CPU_FOREACH(cpu) {
        if(!qemu_cpu_is_self(cpu) || cpu->running || !cpu->halted || cpu_has_work(cpu) || !cpu_work_list_empty(cpu) ||
           cpu->icount_budget || cpu->icount_extra || cpu->neg.icount_decr.u16.low ||
           cpu->cpu_index<0 || cpu->cpu_index>=ICOUNT_CPU_CLOCKS)return -EBUSY;
        LqClock own=lq_clock_read(lq_cpu_clock_storage(cpu));
        if(!lq_tcg_capture_valid_clock(&own) || own.hz!=sample.global.hz || own.period_num!=sample.global.period_num)return -ENOTSUP;
        if(lq_clock_compare(&own,&frontier)>0)frontier=own;
    }
    int64_t target;
    if(__builtin_add_overflow(frontier.now_ps/1000,sample.bias_ns,&target) || target<sample.reported_global_ns)return -ERANGE;
    const int64_t due=qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL,QEMU_TIMER_ATTR_ALL);
    if(due>=0 && due<=target-sample.reported_global_ns)return -EAGAIN;
    seqlock_write_lock(&timers_state.vm_clock_seqlock,&timers_state.vm_clock_lock);
    CPU_FOREACH(cpu)lq_cpu_clock_store(cpu,&frontier);
    lq_clock_store(&lq_global_clock,&frontier);icount_global_ns=lq_clock_projection(&frontier);
    seqlock_write_unlock(&timers_state.vm_clock_seqlock,&timers_state.vm_clock_lock);return 0;
}
int lq_tcg_clock_publish_completed_sample(CPUState *cpu, LqTcgClockSample *out)
{
    if (!out) return -EINVAL;
    LqTcgClockSample sample;
    int status = lq_tcg_clock_capture(cpu, &sample);
    if (status) return status;
    if (sample.mode != LQ_TCG_CLOCK_RATIONAL) return -ENOTSUP;
    if (lq_clock_compare(&sample.own, &sample.global) <= 0) {*out = sample;return 0;}
    CPUState *other;
    CPU_FOREACH(other) {
        if (other == cpu || !icount_cpu_on_timeline(other)) continue;
        if (other->cpu_index < 0 || other->cpu_index >= ICOUNT_CPU_CLOCKS) return -ENOTSUP;
        LqClock frontier = lq_clock_read(lq_cpu_clock_storage(other));
        if (lq_clock_compare(&frontier, &sample.global) < 0) frontier = sample.global;
        if (lq_clock_compare(&sample.own, &frontier) > 0) return -EAGAIN;
    }
    seqlock_write_lock(&timers_state.vm_clock_seqlock, &timers_state.vm_clock_lock);
    lq_clock_store(&lq_global_clock, &sample.own);
    icount_global_ns = lq_clock_projection(&sample.own);
    seqlock_write_unlock(&timers_state.vm_clock_seqlock, &timers_state.vm_clock_lock);
    sample.global = sample.own;
    sample.reported_global_ns = sample.own.now_ps / 1000 + sample.bias_ns;
    *out = sample;
    return 0;
}
int lq_tcg_clock_publish_completed(CPUState *cpu)
{
    LqTcgClockSample sample;
    return lq_tcg_clock_publish_completed_sample(cpu, &sample);
}
int lq_tcg_clock_idle_next(CPUState *cpu, LqTime core_deadline, LqTime queue_now,
                           int64_t expected_bias, uint64_t max_cycles, LqTcgIdleStep *out)
{
    if (!out || core_deadline < 0 || queue_now < 0 || queue_now == LQ_TIME_NEVER) return -EINVAL;
    LqTcgClockSample current;
    int status = lq_tcg_clock_capture(cpu, &current);
    if (status) return status;
    if (current.mode != LQ_TCG_CLOCK_RATIONAL) return -ENOTSUP;
    if (current.bias_ns != expected_bias) return -EXDEV;
    if (!cpu->halted || cpu->stop || cpu->stopped || cpu_has_work(cpu)) return -EAGAIN;
    LqTcgIdleStep step = {.clock = current.own};
    if (!lq_clock_edge(&step.clock, 0, &step.edge) || step.edge < queue_now) return -ERANGE;
    int64_t due = qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL, QEMU_TIMER_ATTR_ALL);
    LqTime native = LQ_TIME_NEVER;
    if (due >= 0) {
        int64_t absolute, raw;
        if (__builtin_add_overflow(current.reported_global_ns, due, &absolute) ||
            __builtin_sub_overflow(absolute, current.bias_ns, &raw) || raw < 0 || raw >= LQ_TIME_NEVER / 1000)
            return -ERANGE;
        native = raw * 1000;
    }
    LqTime next = MIN(native, core_deadline);
    if (next == LQ_TIME_NEVER) return -ENOENT;
    if (next > current.global.now_ps) {
        step.cycles = lq_clock_cycles_to(&step.clock, next);
        if (step.cycles > max_cycles || !lq_clock_advance(&step.clock, step.cycles)) return -ERANGE;
        int64_t projected;
        if (__builtin_add_overflow(step.clock.now_ps / 1000, current.bias_ns, &projected) || projected < 0 ||
            __builtin_add_overflow(next / 1000, current.bias_ns, &projected) || projected < 0) return -ERANGE;
        LqClock global = current.global;global.now_ps = next;global.phase = 0;
        CPUState *other;
        CPU_FOREACH(other) {
            if (other == cpu || !icount_cpu_on_timeline(other)) continue;
            if (other->cpu_index < 0 || other->cpu_index >= ICOUNT_CPU_CLOCKS) return -ENOTSUP;
            LqClock frontier = lq_clock_read(lq_cpu_clock_storage(other));
            if (lq_clock_compare(&frontier, &current.global) < 0) frontier = current.global;
            if (lq_clock_compare(&global, &frontier) > 0) return -EAGAIN;
        }
        seqlock_write_lock(&timers_state.vm_clock_seqlock, &timers_state.vm_clock_lock);
        lq_cpu_clock_store(cpu, &step.clock);
        lq_clock_store(&lq_global_clock, &global);
        icount_global_ns = lq_clock_projection(&global);
        seqlock_write_unlock(&timers_state.vm_clock_seqlock, &timers_state.vm_clock_lock);
        step.edge = next;
    }
    step.native = native <= step.edge;step.native_due_now = due == 0;
    *out = step;
    return 0;
}
