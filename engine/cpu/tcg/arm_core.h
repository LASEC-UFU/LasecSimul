/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_CORE_H
#define LQEMU_TCG_ARM_CORE_H
#include "qemu/typedefs.h"
#include <stdint.h>

typedef struct LqTcgArmCore LqTcgArmCore;
typedef struct LqTcgArmCoreConfig {
    const char *model;
    uint64_t clock_hz;
    unsigned external_irqs, priority_bits;
} LqTcgArmCoreConfig;

/* Internal bootstrap construction, not LqCpuEngine.create: initialized TCG
 * runtime, BQL held, during machine initialization before any CPU exists.
 * Uses a private address-space root and native ARMv7M core devices, without
 * the legacy STM32 SoC/board/peripheral model. Caller owns one reference in
 * addition to the parent's child reference, and retains it while realized.
 */
LqTcgArmCore *lq_tcg_arm_core_new(Object *parent, const char *name, Error **errp);
int lq_tcg_arm_core_realize(LqTcgArmCore *, const LqTcgArmCoreConfig *, Error **errp);
/* Only a never-attempted fresh object can be discarded here. Realized or
 * partially failed realization retains its complete object graph and returns
 * -EBUSY. Remove caller-added memory mappings first. Full CPU retirement/
 * rollback remains separate, never implicit.
 */
int lq_tcg_arm_core_discard_unrealized(LqTcgArmCore *);
MemoryRegion *lq_tcg_arm_core_memory(LqTcgArmCore *);
CPUState *lq_tcg_arm_core_cpu(LqTcgArmCore *);
Clock *lq_tcg_arm_core_clock(LqTcgArmCore *);
#endif
