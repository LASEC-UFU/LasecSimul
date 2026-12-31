/* Private minimal run/accounting receipt, not a public capability.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_RUN_ACCOUNT_RECEIPT_H
#define LQ_RUN_ACCOUNT_RECEIPT_H
#include "lqemu/cpu_checked.h"
typedef struct LqRunAccountReceipt {
    uint32_t struct_size,version;
    LqCpuCheckedRun run;
    uint64_t absolute_cycles;
    uint64_t reserved;
} LqRunAccountReceipt;
typedef int (*LqRunAccountFunction)(LqCpu *,uint64_t,uint32_t,LqRunAccountReceipt *);
#endif
