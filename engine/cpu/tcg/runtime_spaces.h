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
#endif
