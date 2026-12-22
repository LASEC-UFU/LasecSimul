/* Terminal native static unassigned-region lifetime.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_RUNTIME_PHYSMEM_H
#define LQEMU_RUNTIME_PHYSMEM_H
#include "qemu/typedefs.h"
#include <stdbool.h>
Object *lq_tcg_unassigned_region_peek(void);
bool lq_tcg_unassigned_region_cleared(void);
/* Owner/BQL after all spaces/views, machine and QOM trees have retired.
 * Refusals preserve output. Returns the static Object reference, then clears
 * caller-owned static storage; never passes that storage to g_free. */
int lq_tcg_retire_unassigned_region(unsigned *);
#endif
