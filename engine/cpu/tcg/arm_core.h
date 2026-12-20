/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_CORE_H
#define LQEMU_TCG_ARM_CORE_H
#include "qemu/typedefs.h"
#include <stdint.h>

typedef struct LqTcgArmCore LqTcgArmCore;
typedef struct LqTcgArmRunner LqTcgArmRunner;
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
/* Owner under BQL between slices, after stopping all other users/producers.
 * The runner exit gate must already be closed/drained. Pending native CPU
 * work causes refusal; service it while the graph is still live and retry.
 * Cancels the SysTick timer, clears clock callbacks, removes the private
 * core overlays, IRQ outputs and their VMState/bus/reset registrations,
 * drains mapping commits,
 * then invalidates the runner's IO CPU binding. Idempotent for the same
 * owner/runner while CPU and core storage remain live. No CPU/AS/RCU/TCG
 * deallocation or partial-realization rollback; the graph stays retained,
 * with an explicit reference to each of the four unparented devices.
 */
int lq_tcg_arm_core_quiesce_devices(LqTcgArmCore *, LqTcgArmRunner *);
MemoryRegion *lq_tcg_arm_core_memory(LqTcgArmCore *);
CPUState *lq_tcg_arm_core_cpu(LqTcgArmCore *);
Clock *lq_tcg_arm_core_clock(LqTcgArmCore *);
#endif
