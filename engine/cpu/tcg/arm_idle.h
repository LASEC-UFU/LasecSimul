/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_IDLE_H
#define LQEMU_TCG_ARM_IDLE_H
#include "arm_events.h"
typedef struct LqTcgArmIdleResult {
    LqEventStatus queue_status;
    size_t fired;
    uint64_t idle_cycles;
    bool advanced, wakeup, no_event;
} LqTcgArmIdleResult;
/* CPU owner under BQL, between slices, initialized ARM runner, live halted
 * CPU in PSCI_ON. Dispatch one next event time; advance the CPU to its next
 * cycle boundary and global clock to the actual event timestamp. Local IO
 * cycles include the idle interval; raw instructions, activity and prepared
 * allowance do not. Caller retains clock/rate/topology/lifetime ownership.
 * No future event means no jump. Already pending native work means wakeup
 * without a jump. A slower active CPU may refuse global advance with EAGAIN.
 * Negative refusal preserves all state/output. STOPPED/LIMIT remain explicit
 * after callbacks. Caller decides whether to keep idling, run, pause or pace.
 */
int lq_tcg_arm_idle_events(LqTcgArmRunner *, LqEvents *, LqClock *, size_t event_limit,
                          LqTcgArmIdleResult *);
#endif
