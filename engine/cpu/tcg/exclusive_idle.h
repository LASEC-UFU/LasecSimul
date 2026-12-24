/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_EXCLUSIVE_IDLE_H
#define LQEMU_TCG_EXCLUSIVE_IDLE_H
#include "qemu/typedefs.h"
#include "lqemu/cpu_checked.h"
/* Single resumed CPU, native owner/BQL, precise rational clock held against
 * automatic warp. Caller excludes other producers/rate writers. Advances
 * only to the caller frontier or first native timer; dispatches due timers
 * under the same BQL, never charges guest instructions. Refusal preserves
 * output/counter; native dispatch before refusal may have device effects. */
int lq_tcg_exclusive_idle(CPUState *,bool,uint64_t *,uint64_t,LqCpuIdleResult *);
/* Same held rational transaction for an owned retained multi-CPU domain.
 * Active peers bound advancement; behind-own idle can retain global time. */
int lq_tcg_retained_idle(CPUState *,bool,uint64_t *,uint64_t,LqCpuIdleResult *);
#endif
