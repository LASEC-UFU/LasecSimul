/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_RESTORE_CPU_H
#define LQEMU_TCG_ARM_RESTORE_CPU_H
#include "arm_snapshot_cpu.h"
/* CPU leg of an aggregate restore, NOT public LqCpuEngine.load. Owner/BQL,
 * between slices, all other producers excluded and native CPU work drained.
 * Decodes into owned storage before the first write; refusals preserve live
 * CPU/IO. No native VMState load callback consumes the archive. On success
 * restores CPU/common/ARM fields and API cycles, invalidates TB/TLB/hflags,
 * clears transient debugger hits and cancels the prepared allowance. Debug
 * point configuration, RAM, clocks and controllers remain caller-owned.
 * Do not execute again until aggregate controller/clock/IRQ/service policy
 * has completed. Normal native process/prepare must precede execution.
 */
int lq_tcg_arm_restore_cpu(LqTcgArmRunner *, const void *, size_t);
/* Composition-private split for an aggregate transaction. The plan MUST come
 * from the bounded owned CPU decoder. Check under unchanged owner/BQL and
 * exclude writers through commit; commit cannot parse or return a failure. */
int lq_tcg_arm_restore_cpu_plan_check(LqTcgArmRunner *, const LqTcgArmCpuSnapshot *);
void lq_tcg_arm_restore_cpu_plan_commit(LqTcgArmRunner *, const LqTcgArmCpuSnapshot *);
#endif
