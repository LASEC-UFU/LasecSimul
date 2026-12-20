/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_ADDRESS_SPACE_H
#define LQEMU_TCG_ARM_ADDRESS_SPACE_H
#include "qemu/typedefs.h"
#include "qemu/rcu.h"

typedef struct LqTcgAsRetirement {
    struct rcu_head rcu;
    unsigned state, spaces;
} LqTcgAsRetirement;

/* Internal native-physmem composition: no copied CPUAddressSpace layout.
 * Zeroed unpublished receipt, owner/BQL, one private AS, no running CPU or
 * queued work. Other users/producers must already be stopped by the caller.
 * Stops the AS listener, drains its last commit while slots live, destroys
 * slots, then queues completion after the native AS/storage retirements.
 * Keep receipt/CPU/root alive. Completion does not drain nested FlatView
 * callbacks, retire CPU/TCG or permit module unload. Never reuse a receipt.
 */
int lq_tcg_as_retire(CPUState *, MemoryRegion *root, LqTcgAsRetirement *);
bool lq_tcg_as_reclaimed(const LqTcgAsRetirement *);
#endif
