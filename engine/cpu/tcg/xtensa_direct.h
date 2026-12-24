/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_XTENSA_DIRECT_H
#define LQEMU_TCG_XTENSA_DIRECT_H
#include "xtensa_run.h"

/* Explicit private composition replacing only the RR CPU-start/kick hooks.
 * Enable once, on a registered native RCU thread, before qemu_init. That
 * same thread constructs, configures, runs and closes up to two owned CPUs.
 * No new RR thread/fiber, automatic timer loop, checked table or restart.
 */
int lq_tcg_xtensa_direct_enable(void);
int lq_tcg_xtensa_direct_create_cpu(CPUState *);
typedef int (*LqTcgXtensaDirectCall)(CPUState *,void *);
/* Caller outside BQL/current_cpu. Callback runs under BQL with selected CPU
 * TLS, between slices. Native queued work/stop state is serviced before and
 * after the callback; guest code is never run by that service. Reentrancy
 * and foreign threads are refused. Callback
 * must not run guest code or release BQL. Persistent IO/map bindings require
 * the caller's explicit graph lifetime; temporary pointers must not escape. */
int lq_tcg_xtensa_direct_call(CPUState *,LqTcgXtensaDirectCall,void *);
/* Inspect between slices without servicing queued work; pending work refuses.
 * Callback runs under BQL/TLS and must leave native clocks/state unchanged. */
int lq_tcg_xtensa_direct_inspect(CPUState *,LqTcgXtensaDirectCall,void *);
/* Same thread/outside BQL. Own prepare/process pair; exact runner accounting
 * and public stop classification. Native preparation can dispatch due timer
 * callbacks; other native service is explicit, never a hidden RR loop.
 * Unknown exceptions remain status 1 with has_stop=false. Result unchanged
 * on negative status. Callers keep runner, gate, host and maps alive. */
int lq_tcg_xtensa_direct_run(LqTcgXtensaRunner *,uint64_t,LqTcgXtensaRunResult *);
#endif
