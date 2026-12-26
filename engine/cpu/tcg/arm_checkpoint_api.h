/* Native owner dispatch for optional checkpoints. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_CHECKPOINT_API_H
#define LQEMU_TCG_ARM_CHECKPOINT_API_H
#include "arm_checkpoint_owner.h"
#include "lqemu/cpu_checkpoint.h"
enum { LQ_ARM_CHECKPOINT_QUERY,LQ_ARM_CHECKPOINT_BEGIN,LQ_ARM_CHECKPOINT_RESOLVE,
       LQ_ARM_CHECKPOINT_BEGIN_PREFIX,LQ_ARM_CHECKPOINT_COMMIT_PREFIX };
int lq_tcg_arm_checkpoint_call(LqTcgArmInstance *,unsigned,const void *,LqCpuCheckpointState *);
#endif
