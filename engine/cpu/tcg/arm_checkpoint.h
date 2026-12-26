/* Composition-private experimental checkpoint. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_CHECKPOINT_H
#define LQEMU_TCG_ARM_CHECKPOINT_H
#include "arm_checkpoint_owner.h"
#include "arm_restore_cpu.h"
#include "arm_restore.h"
#include "arm_checkpoint_barrier.h"

/* Owner/BQL, M4F exclusive rational CPU, no Core timer binding. An active
 * native SysTick bounds the window at its next queued event; ptimer and queue
 * must remain unchanged. Caller services due timers after commit and before
 * publishing observations or executing another guest unit.
 * Caller excludes every observer, backing writer, device and lifetime change.
 * Complete mutable mapped backing is copied before reserve; all decoding and
 * allocations finish before execution. Requires native pre-MMIO barriers and
 * the instance dispatch guard. This is not a public API or Core reservation.
 * Resolve failures leave ALL legs intact and the checkpoint live. After its
 * clock resolve succeeds, abort performs only prevalidated infallible commits.
 * Raw work counters and concurrent request_exit survive. MMIO is never applied
 * speculatively; ordinary resolve requires abort at MMIO. The opt-in prefix
 * entry certifies a restricted interrupted instruction before retaining its
 * completed predecessors; unsupported cases keep requiring abort/replay.
 */
int lq_tcg_arm_checkpoint_begin(LqTcgArmInstance *,size_t memory_limit,uint64_t *);
int lq_tcg_arm_checkpoint_begin_prefix(LqTcgArmInstance *,size_t memory_limit,uint64_t *);
int lq_tcg_arm_checkpoint_resolve(LqTcgArmInstance *,uint64_t,bool commit);
int lq_tcg_arm_checkpoint_commit_prefix(LqTcgArmInstance *,uint64_t);
int lq_tcg_arm_checkpoint_allowance(const LqTcgArmInstance *,uint64_t requested,uint64_t *allowed);
/* Queue-preserving preflight: ptimer must still equal the owned snapshot.
 * Timer state/queue are not rewritten by checkpoint abort. */
int lq_tcg_arm_checkpoint_ptimer_unchanged(ptimer_state *,const LqTcgControllerSnapshot *);
/* Private additional entry in the composed CPU restorer. Legacy load keeps
 * its original exit-clearing policy; the checkpoint entry never clears it. */
void lq_tcg_arm_checkpoint_cpu_commit(LqTcgArmRunner *,const LqTcgArmCpuSnapshot *);

typedef struct LqTcgArmCheckpointMemory LqTcgArmCheckpointMemory;
int lq_tcg_arm_checkpoint_memory_capture(LqTcgHostIo *,size_t,LqTcgArmCheckpointMemory **);
int lq_tcg_arm_checkpoint_memory_check(const LqTcgArmCheckpointMemory *);
void lq_tcg_arm_checkpoint_memory_commit(const LqTcgArmCheckpointMemory *);
void lq_tcg_arm_checkpoint_memory_free(LqTcgArmCheckpointMemory **);
/* Read only immutable executable backing, rejecting any writable host alias. */
int lq_tcg_arm_checkpoint_code16(const LqTcgArmCheckpointMemory *,uint32_t,uint16_t *);
bool lq_tcg_arm_checkpoint_direct_memory(const LqTcgArmCheckpointMemory *,uint64_t,unsigned);
#endif
