/* Appended after clock_capture.inc in the whole inventory-bound icount unit.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "clock_restore.h"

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
