/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_HOST_IO_H
#define LQEMU_TCG_HOST_IO_H
#include "exec/memory.h"
#include "../include/lqemu/cpu.h"
#include "prepared_run.h"

typedef struct LqTcgHostIo {
    CPUState *cpu;
    LqCpuHost host;
    uint64_t cycles, granted, retracted;
    bool active, mmio_exit;
} LqTcgHostIo;

typedef struct LqTcgHostRegion {
    LqTcgHostIo *io;
    uint32_t base, size;
    unsigned access;
} LqTcgHostRegion;

/* Init/configuration: fresh unpublished storage, live CPU owner under BQL,
 * between slices. Never reinitialize a live/bound context. The caller
 * owns CPU, host opaque, context, region and native mapping lifetimes.
 * All regions of a CPU share one context. No topology changes here.
 */
bool lq_tcg_host_io_init(LqTcgHostIo *io, CPUState *cpu, const LqCpuHost *host);
bool lq_tcg_host_region_init(LqTcgHostRegion *region, LqTcgHostIo *io,
                             uint32_t base, uint32_t size, unsigned access);
extern const MemoryRegionOps lq_tcg_host_region_ops;

/* Same native icount prepare/process pairing as lq_tcg_run_prepared.
 * Counter is local to this CPU, one icount unit per model cycle, not
 * physical cycle accuracy or proof of retired instruction counts.
 * MMIO cycle is zero-based (last cycle of the current instruction).
 * holds_until/repeatable are optional hints; this bridge never caches or
 * skips callbacks. mmio_exit records a callback request in this slice.
 */
bool lq_tcg_host_run_prepared(LqTcgHostIo *io, uint64_t limit,
                             int (*execute)(CPUState *), LqTcgPreparedResult *result);
/* Active precise-icount owner, BQL, at an MMIO boundary (can_do_io): only
 * shorten remaining allowance, preserving exit flags and elapsed/MMIO time.
 * A precise IO instruction is the last instruction of its TB. Other contexts
 * refuse without effects; callers must request an ordinary exit instead. */
bool lq_tcg_host_io_limit_remaining(LqTcgHostIo *, uint64_t limit);
#endif
