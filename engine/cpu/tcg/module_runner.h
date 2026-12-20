/* Experimental library integration. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_MODULE_RUNNER_H
#define LQEMU_TCG_MODULE_RUNNER_H
#include "qemu/typedefs.h"
#include <stdbool.h>
#include <stdint.h>
int lq_tcg_module_exec(CPUState *);
/* Consume an already flushed owned slice. False selects the retained finish. */
bool lq_tcg_module_process_data(CPUState *);
bool lq_tcg_module_idle(void);
bool lq_tcg_module_stop(void);
bool lq_tcg_module_timer_allowed(bool virtual_clock);
void lq_tcg_module_before_timer(int64_t expires_ns, bool virtual_clock);
void lq_tcg_module_after_timer(bool virtual_clock);
CPUState *lq_tcg_module_owner_for_timer(void *timer);
void lq_tcg_module_trace_clock(void);
#endif
