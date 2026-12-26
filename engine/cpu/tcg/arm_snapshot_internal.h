/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_SNAPSHOT_INTERNAL_H
#define LQEMU_TCG_ARM_SNAPSHOT_INTERNAL_H
#include "hw/arm/armv7m.h"
#include "arm_snapshot.h"

/* Shared owner/model guard. No migration hooks or state mutation. */
int lq_tcg_arm_snapshot_context(LqTcgArmRunner *runner, ARMv7MState **system);

/* Same complete wire producer as save(), with one serialization and owned
 * storage. Separate caller output slots; failures preserve both. On success
 * the caller owns *data and releases it with g_free(), including on decode
 * refusal. This is private composition plumbing, not a new snapshot ABI. */
int lq_tcg_arm_snapshot_capture(LqTcgArmRunner *runner,uint8_t **data,size_t *size);
#endif
