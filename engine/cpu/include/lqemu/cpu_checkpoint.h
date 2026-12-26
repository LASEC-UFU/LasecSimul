/* Optional experimental checkpoint capability; checked v2 remains unchanged.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_CPU_CHECKPOINT_H
#define LQEMU_CPU_CHECKPOINT_H
#include "lqemu/cpu_clock.h"
#ifdef __cplusplus
extern "C" {
#endif
#define LQ_CPU_CHECKPOINT_API_VERSION 1u
#define LQ_CPU_CHECKPOINT_PREFIX_API_VERSION 2u
#define LQ_CPU_CHECKPOINT_EXPERIMENTAL 1u
#define LQ_CPU_CHECKPOINT_ACTIVE 1u
#define LQ_CPU_CHECKPOINT_MMIO_BLOCKED 2u
#define LQ_CPU_CHECKPOINT_TIMER_BOUNDED 4u
#define LQ_CPU_CHECKPOINT_IRQ_LINE 8u /* native HARD request sampled, not an IRQ ID */

typedef struct LqCpuCheckpointConfig {
    uint32_t struct_size,flags;
    uint64_t generation,memory_limit;
    uint32_t reserved0,reserved1;
} LqCpuCheckpointConfig;
typedef struct LqCpuCheckpointResolution {
    uint32_t struct_size,commit;
    uint64_t generation,token,reserved;
} LqCpuCheckpointResolution;
typedef struct LqCpuCheckpointState {
    uint32_t struct_size,flags;
    uint64_t generation,token,start_cycles,current_cycles,maximum_cycles;
    int64_t deadline_ns; /* native virtual origin, -1 when unbounded/inactive */
    LqCpuClockState origin,own; /* own is speculative while ACTIVE */
    uint64_t reserved;
} LqCpuCheckpointState;
typedef struct LqCpuCheckpointApi {
    uint32_t api_version,struct_size,flags,reserved;
    int (*query)(LqCpu *,LqCpuCheckpointState *);
    int (*begin)(LqCpu *,const LqCpuCheckpointConfig *,LqCpuCheckpointState *);
    int (*resolve)(LqCpu *,const LqCpuCheckpointResolution *,LqCpuCheckpointState *);
} LqCpuCheckpointApi;

typedef struct LqCpuCheckpointPrefixApi {
    LqCpuCheckpointApi base;
    int (*commit_prefix)(LqCpu *,const LqCpuCheckpointResolution *,LqCpuCheckpointState *);
} LqCpuCheckpointPrefixApi;
/* Lookup version 2 returns the base of this larger table. begin additionally
 * captures eligibility state; query and resolve keep version-1 semantics.
 * commit_prefix accepts only commit=1. A blocked MMIO can commit completed
 * preceding instructions only when native preflight certifies the interrupted
 * instruction has no earlier effects. Unsupported cases return EAGAIN, keeping
 * the checkpoint live for ordinary abort/replay. A v1 begin is never upgraded.
 * The first profile certifies single-access 16-bit Thumb loads/stores from
 * immutable executable backing, with unchanged SP/system/controller state.
 * Writable-code aliases, exception-entry accesses and multi-access operations
 * refuse. No host MMIO is executed by this operation. All external reservation
 * requirements below still apply; this does not accept future Core time. */

/* Serialized owner, outside callbacks/native lock, between completed slices.
 * Optional table: absence/unsupported profiles never authorize larger grants.
 * Native M4F exclusive rational profile only; no service/cohort/Core timers.
 * query returns a nonzero instance/reset generation. begin requires that
 * generation, an explicit EXPERIMENTAL opt-in, size and zero reserved fields.
 * It captures CPU/controllers/all writable mapped backing, then seals the
 * clock. maximum_cycles bounds progress from start_cycles (UINT64_MAX when
 * there is no native timer). Native run also enforces this budget.
 * MMIO is stopped before dispatch; v1 resolve requires abort when MMIO_BLOCKED.
 * resolve validates generation/token; duplicate/stale resolutions refuse.
 * Abort restores guest state/time without rewinding raw executed-work counts.
 * Commit publishes time and dispatches due native timers before returning.
 * Negative calls preserve output; resolution refusals retain the live scope.
 * query has no clock/device side effects. Unsupported modes return ENOTSUP.
 *
 * The caller MUST reserve every external input, writer and observer, including
 * borrowed RAM, through resolution. Do not expose speculative own/registers/
 * RAM as accepted Core state. Reset/map/debug mutation, IRQ, idle and close
 * refuse while active. request_exit remains concurrent and survives resolve.
 * Resolve/abort on the owner before close. This capability alone does not
 * reserve a solver/FPGA/CLP/graph or authorize Scheduler lookahead.
 * Request/output layouts are fixed for this API version; state grows only
 * with a new version. struct_size describes the versioned emitted layout.
 */
const LqCpuCheckpointApi *lq_cpu_checkpoint_api(const char *,uint32_t);
#ifdef __cplusplus
}
#endif
#endif
