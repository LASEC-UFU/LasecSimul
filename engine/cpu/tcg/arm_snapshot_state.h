/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_SNAPSHOT_STATE_H
#define LQEMU_TCG_ARM_SNAPSHOT_STATE_H
#include "arm_snapshot_cpu.h"
#include "arm_snapshot_controllers.h"
#include "clock_restore.h"
#include "arm_snapshot_temporal.h"

enum {
    LQ_TCG_SERVICE_NONE, LQ_TCG_SERVICE_ARCHITECTURAL,
    LQ_TCG_SERVICE_ASYNC, LQ_TCG_SERVICE_SEMIHOST, LQ_TCG_SERVICE_ATOMIC,
};
typedef struct LqTcgSnapshotIrq {
    uint32_t pending_vector, active_count;
    int32_t pending_priority, active_priority, execution_priority;
    bool line_asserted, can_take, ipsr_active;
} LqTcgSnapshotIrq;

typedef struct LqTcgArmSnapshotState {
    LqTcgArmCpuSnapshot cpu;
    LqTcgControllerSnapshot controllers;
    LqTcgClockSample saved_clock, target_clock;
    LqTcgSnapshotIrq irq;
    LqTcgSnapshotTemporal temporal;
    uint32_t pending_service, control_requests;
} LqTcgArmSnapshotState;

/* Joined owned decoding and selected CPU/NVIC consistency checks. Never calls
 * native load, IRQ publication or clock restore. Checks fixed/reserved vector
 * state, implemented priority bits and HARD against the native derived line.
 * Native services/control requests are reported, NEVER executed or approved.
 * IPSR versus active bits is diagnostic: guest SHCSR writes can change active
 * bits independently of IPSR. No borrowed pointers; refusal preserves output.
 * Still NOT aggregate load authorization: temporal/device-phase validation,
 * pending-service policy and atomic state application remain separate work.
 */
int lq_tcg_arm_snapshot_state(LqTcgArmRunner *runner, const void *buf,
                             size_t size, LqTcgArmSnapshotState *out);

/* Internal bridge for already-decoded, bounded states. Reuses native priority
 * helpers on temporary storage, without object realization or IRQ callbacks. */
int lq_tcg_arm_snapshot_irq(LqTcgArmRunner *runner,
                           const LqTcgArmCpuSnapshot *cpu,
                           const LqTcgControllerSnapshot *controllers,
                           LqTcgSnapshotIrq *out);
#endif
