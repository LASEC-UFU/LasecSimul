/* Optional experimental pre-MMIO admission capability; checked v2 is unchanged.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_CPU_IO_ADMISSION_H
#define LQEMU_CPU_IO_ADMISSION_H
#include "lqemu/cpu_checked.h"
#ifdef __cplusplus
extern "C" {
#endif
#define LQ_CPU_IO_ADMISSION_API_VERSION 2u
#define LQ_CPU_IO_ADMISSION_EXPERIMENTAL 1u
#define LQ_CPU_IO_ADMISSION_ENABLED 1u
#define LQ_CPU_IO_ADMISSION_DEFERRED 2u

typedef struct LqCpuIoAdmissionConfig {
    uint64_t generation, revision, allowed_cycle, write_allowed_cycle;
    uint32_t enabled, reserved;
} LqCpuIoAdmissionConfig;
typedef struct LqCpuIoAdmissionState {
    uint64_t generation, revision, allowed_cycle, write_allowed_cycle, deferrals, cycle;
    uint32_t address, size, write, flags;
    int32_t error;
    uint32_t reserved;
} LqCpuIoAdmissionState;
typedef struct LqCpuIoAdmissionApi {
    uint32_t api_version, struct_size, flags, reserved;
    int (*get)(LqCpu *,LqCpuIoAdmissionState *);
    int (*configure)(LqCpu *,const LqCpuIoAdmissionConfig *,LqCpuIoAdmissionState *);
    /* Optional single-owner transaction. When present, combines configure,
     * run, receipt collection and disable in one backend dispatch. On success
     * the receipt retains run fields but generation/revision identify the
     * final disabled state, so callers can configure the next run without a
     * separate get(). */
    int (*run_admitted)(LqCpu *,const LqCpuIoAdmissionConfig *,uint64_t,
                        LqCpuCheckedRun *,LqCpuIoAdmissionState *);
} LqCpuIoAdmissionApi;
/* Same serialized owner/lifetime/reentry rules as checked v2. Negative calls
 * preserve output. Handles and callbacks must remain alive through completion.
 * Initially disabled. A successful configuration checks generation/revision,
 * increments revision and clears the preceding run report. Reset and reopened
 * service bindings receive fresh generations, with admission disabled.
 *
 * When enabled, a run refuses reads beyond allowed_cycle and writes beyond
 * write_allowed_cycle. It restores the unexecuted instruction and returns an
 * ordinary EXIT; get() distinguishes DEFERRED from a host exit. The state
 * reports only the last completed run: configure/new runs clear its report;
 * failed run preflight preserves it. deferrals saturates at UINT64_MAX.
 * error!=0 requires stopping the caller even if the run has a normal stop.
 *
 * This is not a general speculative-execution or Core pacing contract. Callers
 * still bound every run/idle by all external deadlines, own accepted inputs,
 * and must not advance a solver past discovered I/O. Multiple accesses of one
 * instruction share its cycle number. If read/write limits differ, callers
 * must stage every external write until that instruction retires and discard
 * staged effects when any access from that instruction is deferred. Otherwise
 * use identical limits. Physical-cycle accuracy is not provided.
 *
 * Disable before mapping/debug/register/code/clock mutation or save/load.
 * IRQ and request_exit remain supported. Valid reset attempts invalidate the
 * configuration even if native reset subsequently fails. Direct mapped-buffer
 * mutations remain the caller's synchronization responsibility.
 */
const LqCpuIoAdmissionApi *lq_cpu_io_admission_api(const char *,uint32_t);
#ifdef __cplusplus
}
#endif
#endif
