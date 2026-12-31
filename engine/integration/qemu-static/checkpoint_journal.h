/* Private experiment, no public capability or SDK update.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_CHECKPOINT_JOURNAL_H
#define LQ_CHECKPOINT_JOURNAL_H
#include "qemu/typedefs.h"
#include <stdint.h>
typedef struct LqTcgArmCheckpointMemory LqTcgArmCheckpointMemory;
bool lq_checkpoint_journal_tracking(CPUState *);
void lq_checkpoint_journal_before_store(CPUState *,uint64_t,unsigned,uintptr_t);
void lq_checkpoint_journal_arm(LqTcgArmCheckpointMemory *);
void lq_checkpoint_journal_rearm(CPUState *);
int lq_checkpoint_journal_ram(LqTcgArmCheckpointMemory *,uint64_t,unsigned);
int lq_checkpoint_journal_helper(LqTcgArmCheckpointMemory *,uint64_t,unsigned);
#endif
