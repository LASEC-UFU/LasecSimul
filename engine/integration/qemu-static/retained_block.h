/* Private same-instance retained result. Caller owns causal Core admission.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_RETAINED_BLOCK_H
#define LQ_RETAINED_BLOCK_H
#include "lqemu/cpu_checked.h"
#include "lqemu/cpu_clock.h"
enum {LQ_RETAIN_SEAL=1,LQ_RETAIN_APPLY=2,LQ_RETAIN_DISCARD=3};
typedef struct LqRetainedReceipt {
    uint32_t struct_size,version;
    uint64_t token,start_cycles,end_cycles;
    LqCpuClockState own;
    int64_t raw_work;
    uint32_t blocked,reserved;
} LqRetainedReceipt;
/* SEAL consumes an active checkpoint by aborting it after saving its result.
 * APPLY requires unchanged origin and acceptedOwnPs >= the retained own edge;
 * native code cannot itself certify that Core accepted that time.
 * Refusals retain outputs and the current scope/capsule. DISCARD frees only
 * the capsule and never publishes its CPU/RAM/clock or executes guest code.
 * One capsule per owner; no service/cohort/restart or raw-writer lease. */
typedef int (*LqRetainedFunction)(LqCpu *,uint32_t,uint64_t,uint64_t,uint32_t,LqRetainedReceipt *);
#endif
