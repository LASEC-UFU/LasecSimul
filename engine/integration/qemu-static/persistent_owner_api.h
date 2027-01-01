/* Private closed-owner experiment. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_PERSISTENT_OWNER_API_H
#define LQ_PERSISTENT_OWNER_API_H
#include "lqemu/cpu_checked.h"
#include "lqemu/cpu_idle.h"
typedef int (*LqPersistentOwnerCall)(void *);
typedef struct LqPersistentOwnerApi {
    uint32_t struct_size,version;
    int (*enter)(LqCpu *,uint64_t,uint32_t,LqPersistentOwnerCall,void *,uint64_t *);
    int (*run_current)(uint64_t,LqCpuCheckedRun *);
    int (*idle_current)(uint64_t,LqCpuIdleResult *);
    int (*irq_current)(uint32_t,uint32_t);
    int (*query_idle_current)(LqCpuIdleState *);
} LqPersistentOwnerApi;
typedef const LqPersistentOwnerApi *(*LqPersistentOwnerLookup)(uint32_t);
#endif
