/* Private owner-combined accepted-state experiment; original ABIs unchanged.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_LIVE_ACCEPTED_STATE_H
#define LQ_LIVE_ACCEPTED_STATE_H
#include "live_block.h"
#include "lqemu/cpu_idle.h"
enum {LQ_ACCEPTED_EXECUTE=1,LQ_ACCEPTED_RESOLVE,LQ_ACCEPTED_RECOVER,
      LQ_ACCEPTED_WRITE,LQ_ACCEPTED_IRQ,LQ_ACCEPTED_IDLE};
enum {LQ_ACCEPTED_BASIC=1,LQ_ACCEPTED_IDLE_STATE=2};
typedef struct LqAcceptedRequest {
    uint32_t struct_size,version,operation,flags;
    uint64_t budget,accepted,revision,token;
    int64_t cutoff;
    uint32_t address,length;
    const void *data;
} LqAcceptedRequest;
typedef struct LqAcceptedResponse {
    uint32_t struct_size,version,valid,pc_bits;
    uint64_t instance,sequence,revision,pc,cycles;
    int32_t state_status,reserved;
    LqCpuIdleState idle;
    LqCpuIdleResult idle_result;
    LqLiveReceipt receipt;
} LqAcceptedResponse;
typedef struct LqAcceptedApi {
    uint32_t struct_size,version;
    int (*invoke)(LqCpu *,const LqAcceptedRequest *,uint32_t,LqAcceptedResponse *);
} LqAcceptedApi;
typedef const LqAcceptedApi *(*LqAcceptedLookup)(uint32_t);
/* Caller exclusively owns all serialized mutations. valid=0 is not an error
 * in a successful operation: a private token or unavailable metadata requires
 * the original query path. Never expose receipt/PC from an active future as
 * accepted. Async request_exit independently invalidates Core metadata. */
#endif
