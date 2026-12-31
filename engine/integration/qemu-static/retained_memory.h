/* Owner-private mapping witness and forward bytes. No guest VA inference.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_RETAINED_MEMORY_H
#define LQ_RETAINED_MEMORY_H
#include "arm_checkpoint.h"
typedef struct LqRetainedMemory LqRetainedMemory;
int lq_retained_memory_capture(LqTcgArmCheckpointMemory *,LqRetainedMemory **);
void lq_retained_memory_origin(LqRetainedMemory *);
int lq_retained_memory_check(const LqRetainedMemory *);
void lq_retained_memory_apply(const LqRetainedMemory *);
void lq_retained_memory_free(LqRetainedMemory **);
#endif
