/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_SNAPSHOT_CONTROLLERS_H
#define LQEMU_TCG_ARM_SNAPSHOT_CONTROLLERS_H
#include "arm_snapshot.h"
#include "ptimer_snapshot.h"

typedef struct LqTcgSnapshotVector {
    int16_t priority;
    uint8_t enabled, pending, active, level;
} LqTcgSnapshotVector;

typedef struct LqTcgSnapshotClock {
    uint64_t period;
    uint32_t multiplier, divider;
} LqTcgSnapshotClock;

typedef struct LqTcgControllerSnapshot {
    uint64_t saved_ns;
    int64_t shift_ns;
    uint32_t num_irq, priority_group;
    LqTcgSnapshotVector vectors[512];
    LqTcgSnapshotClock ref_clock, cpu_clock, dwt_clock;
    uint32_t systick_control;
    int64_t legacy_tick;
    uint8_t timer_enabled;
    uint64_t timer_limit, timer_delta;
    uint32_t timer_period_frac;
    int64_t timer_period, timer_last, timer_next, timer_expiry;
    uint32_t dwt_control, demcr, dwt_count;
    int64_t dwt_since;
    bool core_timer;
    LqTcgPtimerSnapshot bound_timer;
} LqTcgControllerSnapshot;

/* Decode NVIC/SysTick/DWT after envelope preflight, without native migration
 * callbacks or live state changes. Output owns its values, including translated
 * timestamps; no borrowed payload pointers. Refusal preserves all output bytes.
 * Input must remain immutable during the call and must not overlap output.
 * CPU/common and ARM payloads are NOT validated. This is not a full load plan
 * or permission to invoke native VMState loaders on the original archive.
 */
int lq_tcg_arm_snapshot_controllers(LqTcgArmRunner *runner, const void *buf,
                                   size_t size, LqTcgControllerSnapshot *out);
#endif
