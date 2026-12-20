/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_SNAPSHOT_TEMPORAL_H
#define LQEMU_TCG_ARM_SNAPSHOT_TEMPORAL_H
#include "arm_snapshot_controllers.h"
#include "clock_restore.h"

typedef struct LqTcgSnapshotTemporal {
    int64_t saved_frontier_ns, target_frontier_ns;
    uint64_t interval_ns;
    bool active, exact_ns_origin;
    LqTcgClockDeadline pending;
} LqTcgSnapshotTemporal;

/* Pure validation of decoded controller timestamps and native SysTick interval
 * shapes. Uses both CPU-own and global time for causality. A pending deadline
 * is planned in Core ps, including an exact fractional-origin shift before
 * ceiling. Nonintegral origins are reported, never silently applied as ns.
 * Refusal preserves output. No state load, clock publication or timer enqueue.
 */
int lq_tcg_arm_snapshot_temporal(const LqTcgClockSample *saved,
                                const LqTcgClockSample *target,
                                const LqTcgControllerSnapshot *controllers,
                                LqTcgSnapshotTemporal *out);
#endif
