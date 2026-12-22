/* Private terminal machine retirement. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_RUNTIME_MACHINE_H
#define LQEMU_RUNTIME_MACHINE_H
#include "qemu/typedefs.h"
#include <stdbool.h>
/* Internal composition hooks, never a public provider ABI. */
bool lq_tcg_terminal_runtime_released(void);
bool lq_tcg_retiring_default_bus(BusState *);
BusState *lq_tcg_default_bus_peek(void);
bool lq_tcg_machine_cache_matches(Object *);
void lq_tcg_machine_cache_close(Object *);
bool lq_tcg_machine_cache_closed(void);
unsigned lq_tcg_reset_object_count(Object *);
/* Original owner + BQL, after runtime/regions release. Atomic preflight.
 * Success frees machine, three containers, default bus and accelerator.
 * No restart, public ABI adoption or type/root retirement is implied. */
int lq_tcg_retire_machine(unsigned *);
#endif
