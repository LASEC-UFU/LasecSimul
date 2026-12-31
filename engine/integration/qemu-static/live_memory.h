/* Native map-owner interface, no public ABI.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_LIVE_MEMORY_H
#define LQ_LIVE_MEMORY_H
#include "live_block.h"
#include "arm_checkpoint.h"
int lq_live_memory_bind(LqTcgHostIo *,const LqLiveBinding *,uint32_t,uint64_t);
bool lq_live_memory_bound(CPUState *);
int lq_live_memory_ready(CPUState *,uint64_t);
void lq_live_memory_resolving(CPUState *,bool);
void lq_live_memory_publish(CPUState *);
void lq_live_memory_before_store(CPUState *,uint64_t,unsigned,uintptr_t);
void lq_live_memory_before_helper(CPUState *,uint64_t,unsigned);
uint64_t lq_live_memory_bytes(CPUState *);
void lq_live_memory_release(CPUState *);
#endif
