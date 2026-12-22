/* Read-only native service timeline; no pacing or timer dispatch.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_CPU_SERVICE_TIME_H
#define LQEMU_CPU_SERVICE_TIME_H
#include "cpu_service.h"
#include "cpu_clock.h"
#ifdef __cplusplus
extern "C" {
#endif
#define LQ_CPU_SERVICE_TIME_API_VERSION 1u
typedef struct LqCpuServiceTimeSample {
    uint32_t struct_size,core_index,bound,reserved;
    LqCpuClockState own,global;
    int64_t bias_ns;
    uint64_t session_cycles,generation;
} LqCpuServiceTimeSample;
typedef struct LqCpuServiceTimeApi {
    uint32_t api_version,struct_size;
    int (*sample)(LqCpuService *,uint32_t,LqCpuServiceTimeSample *);
} LqCpuServiceTimeApi;
/* Owner-only between completed slices; never invoke from a host callback.
 * One BQL transaction samples own/global clocks, binding and counters.
 * Read-only: does not publish completed time, dispatch timers, rejoin a CPU,
 * change frequency or advance any counter. Rational clock mode required;
 * legacy mode returns ENOTSUP. All failures preserve output.
 * Raw own can precede global for a dormant/halted CPU: a later native rejoin
 * may move it to global. Do not equate session_cycles with service time.
 * generation increases on each successful binding, even before CPU start.
 * An unbound slot reports session_cycles=0. Each call is coherent; separate
 * calls are not an atomic group snapshot. Returned clocks use native origin;
 * bias_ns applies only to the native reported integer-ns projection.
 * This capability does not imply CPU CLOCK_OPS or Scheduler causality. */
const LqCpuServiceTimeApi *lq_cpu_service_time_api(const char *,uint32_t);
#ifdef __cplusplus
}
#endif
#endif
