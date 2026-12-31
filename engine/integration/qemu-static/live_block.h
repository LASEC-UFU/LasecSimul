/* Private two-plane executor. All bindings/leases retain owner serialization.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_LIVE_BLOCK_H
#define LQ_LIVE_BLOCK_H
#include "lqemu/cpu_checked.h"
#include "lqemu/cpu_clock.h"
enum {LQ_LIVE_ACTIVE=1,LQ_LIVE_ACCEPTED=2,LQ_LIVE_ABORTED=3,LQ_LIVE_STEP=4};
typedef struct LqLiveBinding {
    uint32_t base,size,access,reserved;
    void *accepted;
} LqLiveBinding;
typedef struct LqLiveReceipt {
    uint32_t struct_size,version,stage,blocked;
    int32_t run_status,prepare_status;
    uint64_t token,generation,start_cycles,end_cycles,revision,raw_work,published_bytes;
    LqCpuClockState origin,own;
    LqCpuCheckedRun run;
} LqLiveReceipt;
typedef struct LqLiveApi {
    uint32_t struct_size,version;
    int (*bind)(LqCpu *,const LqLiveBinding *,uint32_t,uint64_t);
    int (*execute)(LqCpu *,uint32_t,uint64_t,uint64_t,uint64_t,uint32_t,LqLiveReceipt *);
    int (*resolve)(LqCpu *,uint64_t,uint32_t,uint64_t,uint64_t,uint32_t,LqLiveReceipt *);
} LqLiveApi;
typedef const LqLiveApi *(*LqLiveLookup)(uint32_t);
/* execute(future=1): begin/run once, retain live CPU/private RAM, return a
 * live token even after post-begin errors. Caller must accept or abort it.
 * execute(future=0): one unit at already accepted own time, publish dirty RAM
 * before host MMIO and on return. Refuses a future completion before execution.
 * resolve(commit=1): caller proves Core accepted the edge and its unchanged
 * participant lease; native code checks time/revision, not Core's whole graph.
 * resolve(commit=0): restore only private CPU/RAM; never overwrite accepted RAM.
 * Revision values are protocol metadata, not an atomic lease on raw pointers.
 * No foreign/raw writer or observer may bypass the owner's reservation.
 * While active, public CPU operations refuse; request_exit remains available. */
#endif
