/* Owner-only recovery and versioned accepted input on the two-plane executor.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_LIVE_INGRESS_H
#define LQ_LIVE_INGRESS_H
#include "live_block.h"
typedef struct LqLiveIngressApi {
    uint32_t struct_size,version;
    /* cutoff is the LAST allowed own-time ps BEFORE the new input's FIFO
     * instant. For a Core event at ns, convert (ns-1)*1000-originPs, not merely
     * eventPs-1; all CPU completions rounding into that ns follow its inputs.
     * -1 permits no completion. acceptedOwnPs never changes Core time.
     * Once rollback starts, failure is reported in receipt.prepare_status;
     * any live token must still be resolved/aborted before admitting input. */
    int (*recover)(LqCpu *,uint64_t,int64_t,uint64_t,uint64_t,uint32_t,LqLiveReceipt *);
    /* These reject an active future, stale revision and insufficient accepted
     * time. Writes update private RAM and EVERY accepted host alias, then bump
     * revision exactly once. IRQ does not advance the CPU instruction clock.
     * The caller must reserve the real source/buffers before these operations;
     * no native API discovers raw writers or certifies a Scheduler lease. */
    int (*write)(LqCpu *,uint32_t,const void *,uint32_t,uint64_t,uint64_t,uint32_t,LqLiveReceipt *);
    int (*irq)(LqCpu *,uint32_t,uint32_t,uint64_t,uint64_t,uint32_t,LqLiveReceipt *);
} LqLiveIngressApi;
typedef const LqLiveIngressApi *(*LqLiveIngressLookup)(uint32_t);
#endif
