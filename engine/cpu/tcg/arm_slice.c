/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "hw/core/cpu.h"
#include "qemu/main-loop.h"
#include "sysemu/cpu-timers.h"
#include "sysemu/replay.h"
#include "sysemu/cpus.h"
#include "accel/tcg/tcg-accel-ops-icount.h"
#include "arm_slice.h"
#include "exec/cpu-common.h"
#include "exec/translation-block.h"
#include "accel/tcg/tcg-accel-ops.h"

int lq_tcg_arm_run_slice(LqTcgArmRunner *runner, uint64_t limit,
                         int (*execute)(CPUState *), LqTcgArmRunResult *output)
{
    if (!runner || !runner->io || !execute || !output || bql_locked())
        return -EINVAL;
    LqTcgHostIo *io = runner->io;
    CPUState *cpu = io->cpu;
    if (!cpu || current_cpu != cpu || !qemu_cpu_is_self(cpu) ||
        qatomic_read(&cpu->running) || io->active ||
        runner->exit_gate.cpu != cpu || !lq_tcg_exit_gate_is_open(&runner->exit_gate))
        return -EINVAL;
    if (icount_enabled() != ICOUNT_PRECISE || replay_mode != REPLAY_MODE_NONE)
        return -ENOTSUP;
    if (cpu->icount_budget || cpu->icount_extra || cpu->neg.icount_decr.u16.low)
        return -EBUSY;
    if (limit > UINT64_MAX - io->cycles) return -ERANGE;

    /* Native address-space commits and other admitted CPU work must finish
     * before generated code sees the mapping. They are normally serviced
     * by the outer native loop, which this transaction does not depend on. */
    if (!cpu_work_list_empty(cpu)) {
        bql_lock();
        process_queued_cpu_work(cpu);
        bql_unlock();
    }
    LqTcgArmRunResult result;
    icount_prepare_for_run(cpu, INT64_MAX);
    /* A unit grant cannot execute a longer TB. Ask for the same count-one
     * translation that native icount would select after rejecting that TB.
     * Preserve every current debug/chaining flag and any pending override.
     * The native decrementer and interrupt/exception paths remain in charge. */
    uint32_t hint = UINT32_MAX;
    if (limit == 1 && execute == tcg_cpu_exec && cpu->icount_budget > 0 &&
        cpu->cflags_next_tb == -1) {
        hint = (curr_cflags(cpu) & ~CF_COUNT_MASK) | 1;
        cpu->cflags_next_tb = hint;
    }
    int status = lq_tcg_arm_run_resolved(runner, limit, execute, &result);
    /* Halt, a host exit or a refusal may leave our unused hint behind.
     * Never clear a different override produced by native execution. */
    if (hint != UINT32_MAX && cpu->cflags_next_tb == hint)
        cpu->cflags_next_tb = -1;
    // Always close, including an execution preflight refusal or native service.
    icount_process_data(cpu);
    g_assert(!bql_locked() && !cpu->icount_budget && !cpu->icount_extra &&
             !cpu->neg.icount_decr.u16.low && !io->active);
    if (status >= 0) *output = result;
    return status;
}
