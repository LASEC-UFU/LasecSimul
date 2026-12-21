/* Checked CPU backend API. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_CPU_CHECKED_H
#define LQEMU_CPU_CHECKED_H
#include "cpu.h"
#ifdef __cplusplus
extern "C" {
#endif
#define LQ_CPU_CHECKED_API_VERSION 2u
#define LQ_CPU_RUN_SERVICE 1

typedef struct LqCpuCreateInfo {
    uint32_t api_version;
    const char *model;
    const void *descriptor;
    size_t descriptor_size;
} LqCpuCreateInfo;
typedef struct LqCpuCheckedRun {
    LqRunResult result;
    bool has_stop; /* stop is valid only when true (run status == 0) */
    int native_service; /* opaque provider diagnostic on RUN_SERVICE */
    int time_status; /* completion failed AFTER execution: stop the scheduler */
} LqCpuCheckedRun;
typedef struct LqCpuIdleResult {
    uint64_t cycles; /* elapsed idle cycles, never guest instructions */
    bool wakeup;
} LqCpuIdleResult;

/* Version 2 is a separate table; v1 layout/lookup remain unchanged.
 * create validates/copies descriptor+host, publishing *out only on success.
 * start binds the caller as owner. A failed start retains a closable handle.
 * All methods except request_exit are serialized on that owner outside the
 * native lock; callbacks may not reenter. Caller excludes ALL handle users
 * before final close, including rejected exit requests. close retains *slot
 * on retries/errors and clears it only after successful retirement. Borrowed
 * map buffers and host opaque storage outlive successful close.
 * Negative operation status preserves result outputs; prior device dispatch
 * may have effects. run==RUN_SERVICE retains elapsed cycles/instructions but
 * has no public stop. time_status must be resolved before continuing.
 * idle advances at most max_cycles to the next internal timer or caller's
 * frontier; it never charges instructions. The caller bounds both run/idle
 * by every external device deadline. It also owns pacing and board restore.
 * save excludes mapped backing; ENOSPC publishes needed, other refusals
 * preserve outputs. load validates before mutation; board input levels must
 * already match. Unsupported profiles/modes return explicit errors.
 */
typedef struct LqCpuEngineChecked {
    uint32_t api_version;
    const char *name;
    const char *const *models;
    bool cycles_per_instruction_exact;
    bool exclusive_native_runtime; /* no concurrent native board/restart */
    int (*create)(const LqCpuCreateInfo *,const LqCpuHost *,LqCpu **);
    int (*start)(LqCpu *);
    int (*close)(LqCpu **);
    int (*reset)(LqCpu *,LqReset);
    int (*map)(LqCpu *,uint32_t,uint32_t,void *,unsigned);
    int (*run)(LqCpu *,uint64_t,LqCpuCheckedRun *);
    bool (*request_exit)(LqCpu *);
    int (*set_irq)(LqCpu *,unsigned,bool);
    int (*cycles)(LqCpu *,uint64_t *);
    int (*get_reg)(LqCpu *,unsigned,uint64_t *,unsigned *);
    int (*set_reg)(LqCpu *,unsigned,uint64_t);
    int (*debug_access)(LqCpu *,uint32_t,void *,size_t,bool);
    int (*breakpoint)(LqCpu *,uint32_t,bool);
    int (*watchpoint)(LqCpu *,uint32_t,uint32_t,unsigned,bool);
    int (*invalidate)(LqCpu *,uint32_t,size_t);
    int (*save)(LqCpu *,void *,size_t,size_t *);
    int (*load)(LqCpu *,const void *,size_t);
    int (*idle)(LqCpu *,uint64_t,LqCpuIdleResult *);
} LqCpuEngineChecked;
const LqCpuEngineChecked *lq_cpu_engine_checked(const char *,uint32_t);
#ifdef __cplusplus
}
#endif
#endif
