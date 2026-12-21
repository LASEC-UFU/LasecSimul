/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_SNAPSHOT_H
#define LQEMU_TCG_ARM_SNAPSHOT_H
#include "arm_run.h"
#include "clock_wire.h"

#define LQ_TCG_ARM_SNAPSHOT_VERSION 2u
#define LQ_TCG_ARM_SNAPSHOT_CORE_VERSION 3u
#define LQ_TCG_ARM_SYSTICK_CORE_VERSION 1u
#define LQ_TCG_ARM_SNAPSHOT_HEADER 288u
#define LQ_TCG_ARM_SNAPSHOT_SECTIONS 5u

/* Save CPU/common, ARM, NVIC, SysTick and DWT; excludes RAM/flash and board
 * peripherals. Owner under BQL between slices, precise icount without replay.
 * buf=NULL queries size. A short buffer returns -ENOSPC and publishes needed;
 * all other errors preserve both outputs. Success publishes the entire blob.
 * Native VMState sections use big endian and a trailing zero sentinel.
 * This experimental format is producer/model-specific, not a migration ABI.
 * Unbound timers retain format v2. Core-bound SysTick uses v3 with an owned
 * numeric section instead of native ptimer VMState. DWT must use its composed
 * logical-clock bridge. Both formats exclude memory and board event sources.
 */
int lq_tcg_arm_save(LqTcgArmRunner *runner, void *buf, size_t size, size_t *needed);

typedef struct LqTcgArmSnapshotSection {
    const uint8_t *data;
    uint32_t size, version, tag;
} LqTcgArmSnapshotSection;

typedef struct LqTcgArmSnapshotView {
    const uint8_t *data;
    size_t size;
    uint64_t saved_ns, cycles;
    int64_t shift_ns;
    uint32_t halt_reason, event_register, crash_occurred;
    bool core_timer;
    LqTcgClockSample clock;
    LqTcgArmSnapshotSection sections[LQ_TCG_ARM_SNAPSHOT_SECTIONS];
} LqTcgArmSnapshotView;

/* Nonmutating envelope preflight under the same owner/model guard as save.
 * Checks header, current model/topology/clocks, timestamp, section versions,
 * boundaries/order/reserved fields and trailing sentinels. Refusal preserves
 * view. Success borrows buf: keep it alive and immutable while using the view.
 * Overlapping input and output storage is refused.
 * DOES NOT validate native payload contents or authorize vmstate_load_state.
 * A complete load must validate/copy those contents before touching live state.
 */
int lq_tcg_arm_snapshot_envelope(LqTcgArmRunner *runner, const void *buf,
                                size_t size, LqTcgArmSnapshotView *view);
#endif
