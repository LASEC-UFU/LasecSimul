/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_SNAPSHOT_INTERNAL_H
#define LQEMU_TCG_ARM_SNAPSHOT_INTERNAL_H
#include "hw/arm/armv7m.h"
#include "arm_snapshot.h"
#include "arm_snapshot_cpu.h"
#include "arm_snapshot_controllers.h"

/* Shared owner/model guard. No migration hooks or state mutation. */
int lq_tcg_arm_snapshot_context(LqTcgArmRunner *runner, ARMv7MState **system);

/* Same complete wire producer as save(), with one serialization and owned
 * storage. Separate caller output slots; failures preserve both. On success
 * the caller owns *data and releases it with g_free(), including on decode
 * refusal. This is private composition plumbing, not a new snapshot ABI. */
int lq_tcg_arm_snapshot_capture(LqTcgArmRunner *runner,uint8_t **data,size_t *size);

/* Private composition only. The envelope is immutable and already validated
 * for this live context on its owner under BQL. The aggregate decoder owns
 * disjoint output storage. Public CPU/controller entry points retain their
 * independent envelope, owner and overlap guards; every field decoder and
 * aggregate IRQ/temporal invariant still runs. Failure preserves output. */
int lq_tcg_arm_snapshot_cpu_view(ARMv7MState *system,const LqTcgArmSnapshotView *view,LqTcgArmCpuSnapshot *out);
int lq_tcg_arm_snapshot_controllers_view(ARMv7MState *system,const LqTcgArmSnapshotView *view,LqTcgControllerSnapshot *out);
#endif
