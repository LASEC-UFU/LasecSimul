/* Terminal retirement of the two global memory spaces, before RCU stop.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_RUNTIME_SPACES_H
#define LQEMU_RUNTIME_SPACES_H
#include <stdbool.h>
typedef struct LqTcgGlobalSpaces {
    unsigned spaces;
    bool spaces_grace_complete, cache_released, views_grace_complete;
} LqTcgGlobalSpaces;
/* Private owner/BQL operation after IO cleanup, CPU/instance disposal and
 * producer quiescence, BEFORE runtime_shutdown joins RCU. Initial rejection
 * leaves output/state unchanged. Once accepted, closing is terminal and
 * EAGAIN/EBUSY retains partial progress; repeat until success. All explicit
 * FlatView pins must be returned; borrowed RCU views may finish their read
 * sections after detachment. No caller may start new external producers.
 * This does not free machine/QOM/type roots, permit restart or unload. */
int lq_tcg_retire_global_spaces(LqTcgGlobalSpaces *);
typedef struct LqTcgMemoryViewStats {
    unsigned live,created,disposed;
    bool closed;
} LqTcgMemoryViewStats;
/* BQL-held diagnostic snapshot of all views, including historical snapshots.
 * The registry hooks must cover every create/destroy in this memory unit. */
int lq_tcg_memory_view_stats(LqTcgMemoryViewStats *);
/* Terminal global-region storage release, only after all views are closed.
 * BQL/original owner required; initial refusal leaves output unchanged. */
int lq_tcg_retire_global_regions(unsigned *);
#endif
