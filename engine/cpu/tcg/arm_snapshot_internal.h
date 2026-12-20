/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_SNAPSHOT_INTERNAL_H
#define LQEMU_TCG_ARM_SNAPSHOT_INTERNAL_H
#include "hw/arm/armv7m.h"
#include "arm_snapshot.h"

/* Shared owner/model guard. No migration hooks or state mutation. */
int lq_tcg_arm_snapshot_context(LqTcgArmRunner *runner, ARMv7MState **system);
#endif
