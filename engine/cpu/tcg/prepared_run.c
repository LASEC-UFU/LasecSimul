/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "hw/core/cpu.h"
#include "exec/cpu-common.h"
#include "sysemu/cpu-timers.h"
#include "sysemu/replay.h"
#include "qemu/main-loop.h"
#include "prepared_run.h"

bool lq_tcg_request_exit(CPUState *cpu)
{
    if (!cpu) {
        return false;
    }
    cpu_exit(cpu);
    return true;
}

bool lq_tcg_run_prepared_retractable(CPUState *cpu, uint64_t limit,
                        int (*execute)(CPUState *), const uint64_t *retracted, LqTcgPreparedResult *result)
{
    if (!cpu || !execute || !result || current_cpu != cpu ||
        !qemu_cpu_is_self(cpu) || bql_locked() || cpu->running ||
        icount_enabled() != ICOUNT_PRECISE || replay_mode != REPLAY_MODE_NONE ||
        (retracted && *retracted) ||
        cpu->icount_budget < 0 || cpu->icount_extra < 0 ||
        (uint64_t)cpu->neg.icount_decr.u16.low + cpu->icount_extra !=
            (uint64_t)cpu->icount_budget) {
        return false;
    }
    uint64_t available = cpu->icount_budget;
    uint64_t granted = limit < available ? limit : available;
    uint64_t low = granted < UINT16_MAX ? granted : UINT16_MAX;
    cpu->icount_budget = granted;
    cpu->neg.icount_decr.u16.low = low;
    cpu->icount_extra = granted - low;
    uint64_t before = (uint64_t)icount_get_raw();
    int exception = granted ? execute(cpu) : EXCP_INTERRUPT;
    /* Flush only what ran, before the caller's matching process_data.
     * Native idle skips consume the decrementer but do not increment raw
     * icount. The later native update sees zero additional instructions.
     */
    icount_update(cpu);
    uint64_t instructions = (uint64_t)icount_get_raw() - before;
    assert(cpu->icount_extra >= 0);
    uint64_t remaining = cpu->neg.icount_decr.u16.low +
                         (uint64_t)cpu->icount_extra;
    uint64_t removed = retracted ? *retracted : 0;
    assert(removed <= granted && remaining <= granted - removed);
    uint64_t elapsed = granted - removed - remaining;
    assert(instructions <= elapsed);
    *result = (LqTcgPreparedResult) {granted, elapsed, exception, instructions, removed};
    return true;
}
bool lq_tcg_run_prepared(CPUState *cpu, uint64_t limit,
                        int (*execute)(CPUState *), LqTcgPreparedResult *result)
{
    return lq_tcg_run_prepared_retractable(cpu, limit, execute, NULL, result);
}
