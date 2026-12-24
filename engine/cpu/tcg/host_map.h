/* Shared mapped backing, policy and retirement. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_HOST_MAP_H
#define LQEMU_TCG_HOST_MAP_H
#include "host_io.h"
#include "qemu/rcu.h"
typedef struct LqTcgHostMapping LqTcgHostMapping;
typedef struct LqTcgHostMapReceipt {
    struct rcu_head rcu;
    unsigned state,pending;
} LqTcgHostMapReceipt;
typedef struct LqTcgHostMap {
    LqTcgHostIo *io;
    MemoryRegion *root;
    LqTcgHostMapping *regions;
    struct LqTcgHostMap *next;
    bool registered;
} LqTcgHostMap;
/* Fresh map on CPU owner/BQL, between slices, one main AS and an installed
 * architecture permission adapter. Buffers/host/IO are borrowed through the
 * last tracked receipt. No CPU architecture or fault model is inferred here.
 * ARM's older map implementation is not yet migrated to this component. */
/* The private SHARED_MAP profile admits exact whole-backing identity through
 * independently owned RAM views of one RAMBlock. Partial writable overlap is
 * still refused. Other builds retain the original writable-alias refusal. */
int lq_tcg_host_map_init(LqTcgHostMap *,LqTcgHostIo *);
int lq_tcg_host_map_add(LqTcgHostMap *,uint32_t,uint32_t,void *,unsigned);
MemoryRegion *lq_tcg_host_map_region(LqTcgHostMap *,uint32_t);
int lq_tcg_host_map_close(LqTcgHostMap *,LqTcgHostMapReceipt *);
bool lq_tcg_host_map_reclaimed(const LqTcgHostMapReceipt *);
/* Called by the architecture's native translation-fill adapter on the same
 * owner. Preserve native permissions, constrain only registered physical
 * ranges, force a per-access refill on partial pages. No CPU fault raised.
 * false leaves permission/page outputs unchanged; caller raises its own
 * native protection cause, or returns false for a nonmutating probe. */
bool lq_tcg_host_map_permissions(CPUState *,uint32_t,unsigned,unsigned,unsigned *,uint32_t *);
/* Owner/BQL between slices. Debug never invokes MMIO, preflights the entire
 * physical range and preserves read output on refusal. Writes intentionally
 * program read-only backing too and invalidate TBs, including RO aliases. */
int lq_tcg_host_map_debug(LqTcgHostMap *,uint32_t,void *,size_t,bool);
int lq_tcg_host_map_invalidate(LqTcgHostMap *,uint32_t,size_t);
#endif
