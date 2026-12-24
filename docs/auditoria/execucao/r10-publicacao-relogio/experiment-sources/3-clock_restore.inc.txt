/* Appended after clock_capture.inc in the whole inventory-bound icount unit.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "clock_restore.h"

static unsigned lq_restore_warp_depth;
static CPUState *lq_restore_warp_cpu;
bool lq_tcg_clock_warp_held(void)
{
    return qatomic_read(&lq_restore_warp_depth) != 0;
}
int lq_tcg_clock_hold_native_warp(CPUState *cpu, bool enter)
{
    LqTcgClockSample current;
    int status = lq_tcg_clock_capture(cpu, &current);
    if (status) return status;
    unsigned depth = qatomic_read(&lq_restore_warp_depth);
    if (enter) {
        if (depth && lq_restore_warp_cpu != cpu) return -EBUSY;
        if (depth == UINT_MAX) return -EOVERFLOW;
        lq_restore_warp_cpu = cpu;qatomic_set(&lq_restore_warp_depth, depth + 1);
    } else {
        if (!depth || lq_restore_warp_cpu != cpu) return -EINVAL;
        qatomic_set(&lq_restore_warp_depth, depth - 1);
        if (depth == 1) lq_restore_warp_cpu = NULL;
    }
    return 0;
}
int lq_tcg_clock_publish_completed_single(CPUState *cpu)
{
    LqTcgClockSample current;
    int status = lq_tcg_clock_capture(cpu, &current);
    if (status) return status;
    if (first_cpu != cpu || CPU_NEXT(cpu)) return -ENOTSUP;
    /* Capture and single-owner validation still run before this no-op. */
    if (current.mode == LQ_TCG_CLOCK_RATIONAL) {
        if (lq_clock_compare(&current.own, &current.global) <= 0) return 0;
    } else if (current.legacy_own_ns <= current.legacy_global_ns) return 0;
    seqlock_write_lock(&timers_state.vm_clock_seqlock, &timers_state.vm_clock_lock);
    if (current.mode == LQ_TCG_CLOCK_RATIONAL) {
        if (lq_clock_compare(&current.own, &current.global) > 0) {
            lq_clock_store(&lq_global_clock, &current.own);
            icount_global_ns = lq_clock_projection(&current.own);
        }
    } else if (current.legacy_own_ns > current.legacy_global_ns) {
        icount_global_ns = current.legacy_own_ns;
    }
    seqlock_write_unlock(&timers_state.vm_clock_seqlock, &timers_state.vm_clock_lock);
    return 0;
}

int lq_tcg_clock_restore(CPUState *cpu, const LqTcgClockSample *saved, bool apply)
{
    if (!saved) {
        return -EINVAL;
    }
    LqTcgClockSample current, target;
    int status = lq_tcg_clock_capture(cpu, &current);
    if (!status) {
        status = lq_tcg_clock_translate(saved, &current, &target);
    }
    if (status || !apply) {
        return status;
    }
    seqlock_write_lock(&timers_state.vm_clock_seqlock, &timers_state.vm_clock_lock);
    if (target.mode == LQ_TCG_CLOCK_RATIONAL) {
        lq_cpu_clock_store(cpu, &target.own);
    } else {
        *icount_cpu_clock(cpu) = target.legacy_own_ns;
    }
    seqlock_write_unlock(&timers_state.vm_clock_seqlock, &timers_state.vm_clock_lock);
    return 0;
}
#include "clock_frequency.inc"
