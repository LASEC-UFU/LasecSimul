/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_XTENSA_CORE_H
#define LQEMU_TCG_XTENSA_CORE_H
#include "qemu/typedefs.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct LqTcgXtensaCore LqTcgXtensaCore;
typedef struct LqTcgXtensaCoreConfig {
    const char *model; /* esp32-lx6 or esp32s3-lx7; never a native type name */
    uint64_t clock_hz;
    unsigned core_id; /* 0 or 1; PRID follows the corresponding native chip */
} LqTcgXtensaCoreConfig;

/* Initialized precise-TCG runtime, BQL, during machine construction before
 * owners start. Creates a private empty 32-bit memory root and a clock.
 * Caller holds a reference in addition to the parent's child reference.
 * There is no legacy SoC/board, ROM load, peripheral, global-memory alias or
 * default RAM mapping. Caller supplies every region and its lifetime.
 */
LqTcgXtensaCore *lq_tcg_xtensa_core_new(Object *,const char *,Error **);
/* Up to two owned CPUs of one model and frequency per native runtime.
 * All validation precedes CPU allocation. A native realize attempt, even
 * failed, retains its graph and reserves its slot; no automatic reuse/free.
 * LX7 owns aligned, zero-initialized extension state required by its TIE.
 */
int lq_tcg_xtensa_core_realize(LqTcgXtensaCore *,const LqTcgXtensaCoreConfig *,Error **);
bool lq_tcg_xtensa_core_realization_started(const LqTcgXtensaCore *);
/* Fresh graphs only: no mapped children, external references or CPU attempt.
 * Successful discard consumes caller/parent references. Realized graphs,
 * their CPU/AS/timers/extension and backing remain pinned until a separate
 * retirement protocol exists. This is not a reusable checked provider yet.
 */
int lq_tcg_xtensa_core_discard_unrealized(LqTcgXtensaCore *);
MemoryRegion *lq_tcg_xtensa_core_memory(LqTcgXtensaCore *);
CPUState *lq_tcg_xtensa_core_cpu(LqTcgXtensaCore *);
Clock *lq_tcg_xtensa_core_clock(LqTcgXtensaCore *);
#endif
