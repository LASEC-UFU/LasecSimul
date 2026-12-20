/* SPDX-License-Identifier: GPL-3.0-or-later
 * Appended to the whole inventory-bound accel/tcg/icount-common.c, without
 * copying its private layout, clock registry or synchronization algorithms.
 */
#include "qemu/main-loop.h"
#include <math.h>
#include "sysemu/replay.h"
#include "clock_capture.h"

static bool lq_tcg_capture_valid_clock(const LqClock *clock)
{
    return clock->now_ps >= 0 && clock->now_ps < LQ_TIME_NEVER &&
           clock->hz && clock->hz <= UINT64_C(1000000000000000) &&
           clock->period_num >= clock->hz &&
           clock->period_num <= UINT64_C(1000000000000000) &&
           clock->phase < clock->hz;
}

int lq_tcg_clock_capture(CPUState *cpu, LqTcgClockSample *out)
{
    if (!out || !cpu || current_cpu != cpu || !qemu_cpu_is_self(cpu) ||
        !bql_locked() || qatomic_read(&cpu->running) ||
        icount_enabled() != ICOUNT_PRECISE || replay_mode != REPLAY_MODE_NONE ||
        cpu->icount_budget < 0 || cpu->icount_extra < 0 ||
        (uint64_t)cpu->icount_budget !=
        (uint64_t)cpu->neg.icount_decr.u16.low + cpu->icount_extra) {
        return -EINVAL;
    }
    if (cpu->cpu_index < 0 || cpu->cpu_index >= ICOUNT_CPU_CLOCKS || icount_speculating) {
        return -ENOTSUP;
    }
    LqTcgClockSample sample = {0};
    unsigned sequence;
    do {
        sequence = seqlock_read_begin(&timers_state.vm_clock_seqlock);
        sample.bias_ns = qatomic_read_i64(&timers_state.qemu_icount_bias);
        if (lq_icount_enabled()) {
            sample.mode = LQ_TCG_CLOCK_RATIONAL;
            sample.own = lq_clock_read(lq_cpu_clock_storage(cpu));
            sample.global = lq_clock_read(&lq_global_clock);
        } else {
            sample.mode = LQ_TCG_CLOCK_LEGACY;
            sample.legacy_own_ns = *icount_cpu_clock(cpu);
            sample.legacy_global_ns = icount_global_ns;
            sample.legacy_period_ps = ps_per_inst;
        }
    } while (seqlock_read_retry(&timers_state.vm_clock_seqlock, sequence));
    int64_t own_ns, global_ns;
    if (sample.mode == LQ_TCG_CLOCK_RATIONAL) {
        if (!lq_tcg_capture_valid_clock(&sample.own) ||
            !lq_tcg_capture_valid_clock(&sample.global)) {
            return -ERANGE;
        }
        own_ns = sample.own.now_ps / 1000;
        global_ns = sample.global.now_ps / 1000;
    } else {
        if (!isfinite(sample.legacy_own_ns) || !isfinite(sample.legacy_global_ns) ||
            !isfinite(sample.legacy_period_ps) || sample.legacy_period_ps <= 0 ||
            sample.legacy_own_ns < 0 || sample.legacy_global_ns < 0 ||
            sample.legacy_own_ns >= 0x1p63 || sample.legacy_global_ns >= 0x1p63) {
            return -ERANGE;
        }
        own_ns = sample.legacy_own_ns;
        global_ns = sample.legacy_global_ns;
    }
    int64_t absolute_own;
    if (__builtin_add_overflow(own_ns, sample.bias_ns, &absolute_own) ||
        __builtin_add_overflow(global_ns, sample.bias_ns, &sample.reported_global_ns) ||
        absolute_own < 0 || sample.reported_global_ns < 0) {
        return -ERANGE;
    }
    *out = sample;
    return 0;
}
