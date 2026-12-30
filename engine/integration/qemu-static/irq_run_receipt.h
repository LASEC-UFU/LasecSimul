/* Private aggregate-run experiment, not a public CPU capability.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_TEST_IRQ_RUN_RECEIPT_H
#define LQ_TEST_IRQ_RUN_RECEIPT_H
#include "lqemu/cpu_checked.h"
#include "lqemu/cpu_idle.h"
typedef struct LqTestIrqRunReceipt {
    uint32_t struct_size,version;
    LqCpuCheckedRun run;
    uint64_t absolute_cycles;
    LqCpuIdleState idle;
    uint32_t regs[16],xpsr,pending;
    int32_t sample_status;
    uint32_t reserved;
} LqTestIrqRunReceipt;
typedef int (*LqTestIrqRunFunction)(LqCpu *,uint64_t,uint32_t,LqTestIrqRunReceipt *);
#endif
