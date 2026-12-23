/* Optional read-only idle planning. The checked v2 table is unchanged.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_CPU_IDLE_H
#define LQEMU_CPU_IDLE_H
#include "cpu_clock.h"
#ifdef __cplusplus
extern "C" {
#endif
#define LQ_CPU_IDLE_API_VERSION 1u
typedef struct LqCpuIdleState {
    LqCpuClockState own;
    int64_t deadline_ps; /* raw clock origin; INT64_MAX means no native timer */
    bool sleeping; /* halted with no architectural/host work pending */
} LqCpuIdleState;
typedef struct LqCpuIdleApi {
    uint32_t api_version,struct_size;
    int (*query)(LqCpu *,LqCpuIdleState *);
} LqCpuIdleApi;
/* Owner, between slices, excludes other timer/clock writers. Query neither
 * advances time/counters nor dispatches timers or clears pending work. The
 * snapshot expires at the next serialized mutation. Only a rational,
 * single-core native profile is supported. Service handles require the
 * "tcg-arm-service" table; two-core services and legacy clocks return
 * ENOTSUP. Refusals preserve output bytes. */
const LqCpuIdleApi *lq_cpu_idle_api(const char *engine,uint32_t version);
#ifdef __cplusplus
}
#endif
#endif
