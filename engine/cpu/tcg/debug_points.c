/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "hw/core/cpu.h"
#include "exec/breakpoint.h"
#include "qemu/main-loop.h"
#include "debug_points.h"

static bool allowed(CPUState *cpu)
{
    return cpu && current_cpu == cpu && qemu_cpu_is_self(cpu) &&
           bql_locked() && !qatomic_read(&cpu->running);
}

int lq_tcg_breakpoint(CPUState *cpu, uint32_t address, bool on)
{
    if (!allowed(cpu)) {
        return -EINVAL;
    }
    if (!on) {
        return cpu_breakpoint_remove(cpu, address, BP_GDB);
    }
    CPUBreakpoint *bp;
    QTAILQ_FOREACH(bp, &cpu->breakpoints, entry) {
        if (bp->pc == address && bp->flags == BP_GDB) {
            return 0;
        }
    }
    return cpu_breakpoint_insert(cpu, address, BP_GDB, NULL);
}

int lq_tcg_watchpoint(CPUState *cpu, uint32_t address, uint32_t size,
                     unsigned access, bool on)
{
    if (!allowed(cpu) || !size || (uint64_t)address + size > (UINT64_C(1) << 32) ||
        !access || (access & ~3u)) {
        return -EINVAL;
    }
    int flags = BP_GDB | BP_STOP_BEFORE_ACCESS;
    if (access & 1u) {
        flags |= BP_MEM_READ;
    }
    if (access & 2u) {
        flags |= BP_MEM_WRITE;
    }
    if (!on) {
        CPUWatchpoint *hit = cpu->watchpoint_hit;
        if (hit && hit->vaddr == address && hit->len == size &&
            (hit->flags & ~BP_WATCHPOINT_HIT) == flags) {
            cpu->watchpoint_hit = NULL;
        }
        return cpu_watchpoint_remove(cpu, address, size, flags);
    }
    CPUWatchpoint *wp;
    QTAILQ_FOREACH(wp, &cpu->watchpoints, entry) {
        if (wp->vaddr == address && wp->len == size &&
            (wp->flags & ~BP_WATCHPOINT_HIT) == flags) {
            return 0;
        }
    }
    return cpu_watchpoint_insert(cpu, address, size, flags, NULL);
}
