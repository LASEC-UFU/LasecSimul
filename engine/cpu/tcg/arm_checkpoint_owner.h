/* Minimal owner visibility; no controller/clock layout in the dispatcher.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_CHECKPOINT_OWNER_H
#define LQEMU_TCG_ARM_CHECKPOINT_OWNER_H
#include "arm_instance.h"
bool lq_tcg_arm_checkpoint_active(const LqTcgArmInstance *);
#endif
