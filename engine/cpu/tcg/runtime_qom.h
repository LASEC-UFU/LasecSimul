/* Private terminal QOM root trees, before type-table retirement.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_RUNTIME_QOM_H
#define LQEMU_RUNTIME_QOM_H
#include "qemu/typedefs.h"
#include <stdbool.h>
typedef struct LqTcgQomRoots { unsigned roots,objects;bool closed; } LqTcgQomRoots;
/* Borrowed cache identities. Never instantiate a root for diagnostics. */
Object *lq_tcg_qom_root_peek(bool internal);
bool lq_tcg_qom_roots_closed(void);
/* BQL/original runtime owner after machine/reset retirement. Refusals leave
 * output and both trees unchanged. Only sole-owner pure-container trees
 * with native child properties qualify; no arbitrary object callbacks. */
int lq_tcg_retire_qom_roots(LqTcgQomRoots *);
#endif
