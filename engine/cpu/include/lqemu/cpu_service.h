/* Optional checked CPU service capability. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_CPU_SERVICE_H
#define LQEMU_CPU_SERVICE_H
#include "cpu_checked.h"
#ifdef __cplusplus
extern "C" {
#endif
#define LQ_CPU_SERVICE_API_VERSION 1u
#define LQ_CPU_SERVICE_REUSABLE_SESSIONS 1u
#define LQ_CPU_SERVICE_MULTIPLE_CORES 2u
#define LQ_CPU_SERVICE_SERIAL_OWNER 4u
#define LQ_CPU_SERVICE_EXPERIMENTAL 8u
#define LQ_CPU_SERVICE_FRONTIER 0x4c510001
#define LQ_CPU_SERVICE_BASIC_OPS 1u
#define LQ_CPU_SERVICE_DEBUG_OPS 2u
#define LQ_CPU_SERVICE_IRQ_OPS 4u
#define LQ_CPU_SERVICE_TIMER_OPS 8u
#define LQ_CPU_SERVICE_IDLE_OPS 16u
#define LQ_CPU_SERVICE_CLOCK_OPS 32u
#define LQ_CPU_SERVICE_SNAPSHOT_OPS 64u
typedef struct LqCpuService LqCpuService;
typedef struct LqCpuServiceInfo {
    uint32_t api_version;
    uint32_t core_count;
    const LqCpuCreateInfo *cores;
} LqCpuServiceInfo;
/* Independent table: no v1/v2 layout or default engine selection changes.
 * Profiles are copied by create. start creates all native cores on its owner
 * without guest execution. open binds one session to an idle core; callers
 * use cpu->start/map/reset/run/close and retain buffers through close success.
 * Handles belong only to this capability's cpu table, never a legacy engine
 * or its clock table. CLOCK_OPS uses lq_cpu_clock_api("tcg-arm-service",1):
 * the current provider supports one rational core only, returns ENOTSUP for
 * two cores/legacy, and restores the immutable profile frequency at begin
 * of an unbound epoch, preserving native time/phase/counters.
 * Service start retries EAGAIN until ready on the owner.
 * Service close refuses live CPU handles before beginning terminal shutdown.
 * All calls except cpu->request_exit are serialized on the start owner.
 * Caller excludes ALL handle users before successful close, including late
 * rejected requests. Failed native start remains owned; unsupported partial
 * cleanup must retain the handle/resources and report a refusal.
 * max_cores/flags describe this provider. A non-null CPU method may return
 * ENOTSUP: idle/timer support requires its flags and a supported rational
 * profile. Clocks, snapshots and full board causality are NOT implied by
 * reusable sessions. RUN_SERVICE + FRONTIER means no
 * instruction allowance: schedule peers; do not spin or invent cycles.
 * No restart after terminal service shutdown or FreeLibrary is promised. */
typedef struct LqCpuServiceApi {
    uint32_t api_version;
    uint32_t struct_size;
    uint32_t flags;
    uint32_t max_cores;
    uint64_t supported_cpu_ops;
    const LqCpuEngineChecked *cpu;
    int (*create)(const LqCpuServiceInfo *,LqCpuService **);
    int (*start)(LqCpuService *);
    int (*open)(LqCpuService *,uint32_t,const LqCpuHost *,LqCpu **);
    int (*close)(LqCpuService **);
} LqCpuServiceApi;
const LqCpuServiceApi *lq_cpu_service_api(const char *,uint32_t);
#ifdef __cplusplus
}
#endif
#endif
