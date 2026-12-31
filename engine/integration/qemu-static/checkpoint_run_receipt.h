/* Private begin/run/sample experiment. No production capability lookup.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_TEST_CHECKPOINT_RUN_H
#define LQ_TEST_CHECKPOINT_RUN_H
#include "lqemu/cpu_checked.h"
#include "lqemu/cpu_checkpoint.h"
typedef struct LqTestCheckpointRunReceipt {
    uint32_t struct_size,version;
    LqCpuCheckpointState opened,current;
    LqCpuCheckedRun run;
    uint32_t regs[16],xpsr,pending;
    int32_t run_status,sample_status;
    uint32_t stage,reserved;
} LqTestCheckpointRunReceipt;
/* Negative return: begin refused, no guest work, output unchanged.
 * Zero return: scope WAS opened; receipt must be handled even if run/sample
 * failed. opened.token always identifies a live scope requiring resolution.
 * stage 1 means opened, 2 attempted run, 3 sampled. No auto commit/abort.
 * Caller reserves every writer/observer and owns rollback/lifetime. */
typedef int (*LqTestCheckpointRunFunction)(LqCpu *,const LqCpuCheckpointConfig *,
    uint64_t,uint32_t,uint32_t,LqTestCheckpointRunReceipt *);
#endif
