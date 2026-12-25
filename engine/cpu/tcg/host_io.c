/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "hw/core/cpu.h"
#include "qemu/main-loop.h"
#include "sysemu/cpu-timers.h"
#include "sysemu/replay.h"
#include "host_io.h"
#include "io_admission.h"
#include "io_admission.inc"

static bool owner(CPUState *cpu)
{
    return cpu && current_cpu == cpu && qemu_cpu_is_self(cpu);
}

bool lq_tcg_host_io_init(LqTcgHostIo *io, CPUState *cpu, const LqCpuHost *host)
{
    if (!io || !host || !host->mmio_read || !host->mmio_write ||
        !owner(cpu) || !bql_locked() || qatomic_read(&cpu->running)) {
        return false;
    }
    *io = (LqTcgHostIo) {.cpu = cpu, .host = *host};
    return true;
}

bool lq_tcg_host_region_init(LqTcgHostRegion *region, LqTcgHostIo *io,
                             uint32_t base, uint32_t size, unsigned access)
{
    if (!region || !io || !owner(io->cpu) || !bql_locked() || io->active ||
        qatomic_read(&io->cpu->running) || !size ||
        (uint64_t)base + size > (UINT64_C(1) << 32) ||
        !access || (access & ~(LQ_ACCESS_READ | LQ_ACCESS_WRITE))) {
        return false;
    }
    *region = (LqTcgHostRegion) {io, base, size, access};
    return true;
}

bool lq_tcg_host_run_prepared(LqTcgHostIo *io, uint64_t limit,
                             int (*execute)(CPUState *), LqTcgPreparedResult *result)
{
    if (!io || io->active || !owner(io->cpu) || io->cpu->icount_budget < 0) {
        return false;
    }
    uint64_t granted = MIN(limit, (uint64_t)io->cpu->icount_budget);
    if (granted > UINT64_MAX - io->cycles) {
        return false;
    }
    bool previous_exit = io->mmio_exit;
    uint64_t previous_retracted = io->retracted;
    io->granted = granted;
    io->retracted = 0;
    io->active = true;
    io->mmio_exit = false;
    bool ok = lq_tcg_run_prepared_retractable(io->cpu, limit, execute, &io->retracted, result);
    io->active = false;
    io->granted = 0;
    io->retracted = ok ? 0 : previous_retracted;
    if (ok) {
        io->cycles += result->slots;
    } else {
        io->mmio_exit = previous_exit;
    }
    return ok;
}
bool lq_tcg_host_io_limit_remaining(LqTcgHostIo *io, uint64_t limit)
{
    CPUState *cpu = io ? io->cpu : NULL;
    if (!io || !owner(cpu) || !bql_locked() || !io->active ||
        !qatomic_read(&cpu->running) || !cpu->neg.can_do_io ||
        icount_enabled() != ICOUNT_PRECISE || replay_mode != REPLAY_MODE_NONE ||
        cpu->icount_budget < 0 || cpu->icount_extra < 0 || io->retracted > io->granted) return false;
    uint64_t remaining = cpu->neg.icount_decr.u16.low + (uint64_t)cpu->icount_extra;
    uint64_t effective = io->granted - io->retracted;
    if (remaining > effective || (uint64_t)cpu->icount_budget < remaining ||
        (uint64_t)cpu->icount_budget > effective) return false;
    if (limit >= remaining) return true;
    if ((uint64_t)cpu->icount_budget != remaining) icount_update(cpu);
    g_assert((uint64_t)cpu->icount_budget == remaining);
    io->retracted += remaining - limit;
    cpu->icount_budget = limit;
    cpu->neg.icount_decr.u16.low = MIN(limit, UINT16_MAX);
    cpu->icount_extra = limit - cpu->neg.icount_decr.u16.low;
    return true;
}

static bool access_cycle(LqTcgHostRegion *region, hwaddr offset, unsigned size,
                          unsigned access, uint64_t *cycle)
{
    LqTcgHostIo *io = region->io;
    if (!io || !io->active || !owner(io->cpu) ||
        !qatomic_read(&io->cpu->running) || !io->cpu->neg.can_do_io ||
        !(region->access & access) || (size != 1 && size != 2 && size != 4) ||
        offset >= region->size || size > region->size - offset) {
        return false;
    }
    if(!lq_tcg_io_admission_accepts(region,offset,size,access))return false;
    icount_update(io->cpu);
    uint64_t remaining = io->cpu->neg.icount_decr.u16.low +
                         (uint64_t)io->cpu->icount_extra;
    if (io->retracted > io->granted || remaining >= io->granted - io->retracted) {
        return false;
    }
    *cycle = io->cycles + io->granted - io->retracted - remaining - 1;
    return true;
}

static void finish(LqTcgHostIo *io, const LqMmioResult *result)
{
    if (result->exit) {
        io->mmio_exit = true;
        lq_tcg_request_exit(io->cpu);
    }
}

static MemTxResult read_host(void *opaque, hwaddr offset, uint64_t *value,
                              unsigned size, MemTxAttrs attrs)
{
    LqTcgHostRegion *region = opaque;
    uint64_t cycle;
    if (!access_cycle(region, offset, size, LQ_ACCESS_READ, &cycle)) {
        return MEMTX_ERROR;
    }
    LqMmioResult result = {0};
    LqTcgHostIo *io = region->io;
    *value = io->host.mmio_read(io->host.opaque, region->base + offset,
                               size, cycle, &result);
    finish(io, &result);
    return MEMTX_OK;
}

static MemTxResult write_host(void *opaque, hwaddr offset, uint64_t value,
                               unsigned size, MemTxAttrs attrs)
{
    LqTcgHostRegion *region = opaque;
    uint64_t cycle;
    if (!access_cycle(region, offset, size, LQ_ACCESS_WRITE, &cycle)) {
        return MEMTX_ERROR;
    }
    LqMmioResult result = {0};
    LqTcgHostIo *io = region->io;
    io->host.mmio_write(io->host.opaque, region->base + offset, value,
                        size, cycle, &result);
    finish(io, &result);
    return MEMTX_OK;
}

const MemoryRegionOps lq_tcg_host_region_ops = {
    .read_with_attrs = read_host,
    .write_with_attrs = write_host,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = {.min_access_size = 1, .max_access_size = 4, .unaligned = true},
    .impl = {.min_access_size = 1, .max_access_size = 4, .unaligned = true},
};
