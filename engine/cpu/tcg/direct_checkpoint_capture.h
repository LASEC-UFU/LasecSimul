/* Private capture experiment; public snapshots and restore ABI are unchanged.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_DIRECT_CHECKPOINT_CAPTURE_H
#define LQ_DIRECT_CHECKPOINT_CAPTURE_H
#include "arm_snapshot_state.h"
#include "hw/arm/armv7m.h"
int lq_direct_checkpoint_capture(LqTcgArmRunner *,LqTcgArmSnapshotState *);
int lq_direct_checkpoint_ptimer(ptimer_state *,LqTcgControllerSnapshot *);
int lq_direct_checkpoint_irq(LqTcgArmRunner *,const LqTcgArmCpuSnapshot *,
                             const LqTcgControllerSnapshot *,LqTcgSnapshotIrq *);
#endif
