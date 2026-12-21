/* Optional checked CPU frequency capability; base API v2 stays unchanged.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_CPU_CLOCK_H
#define LQEMU_CPU_CLOCK_H
#include "cpu_checked.h"
#ifdef __cplusplus
extern "C" {
#endif
#define LQ_CPU_CLOCK_API_VERSION 1u
typedef struct LqCpuClockState {
    int64_t now_ps;
    uint64_t period_num,denominator,phase,frequency_hz;
} LqCpuClockState;
typedef struct LqCpuClockApi {
    uint32_t api_version;
    int (*get)(LqCpu *,LqCpuClockState *);
    int (*set_hz)(LqCpu *,uint64_t,LqCpuClockState *);
} LqCpuClockApi;
/* Same owner/lifetime/reentry guards as checked v2, between completed slices.
 * Rational single-CPU native profile only; legacy returns ENOTSUP.
 * set_hz preserves exact own/global/counter instants and cycle/instruction
 * counts, and propagates the physical clock to native SysTick/DWT. No pacing
 * or board/RCC mutation. Exact common-denominator overflow is refused.
 * Failures preserve outputs; callers exclude other device/clock writers and
 * service completed native time through normal run/idle before this call. */
const LqCpuClockApi *lq_cpu_clock_api(const char *engine,uint32_t version);
#ifdef __cplusplus
}
#endif
#endif
