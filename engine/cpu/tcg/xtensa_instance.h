/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_XTENSA_INSTANCE_H
#define LQEMU_TCG_XTENSA_INSTANCE_H
#include "xtensa_core.h"
#include "xtensa_direct.h"
typedef struct LqTcgXtensaInstance LqTcgXtensaInstance;
typedef enum LqTcgXtensaInstancePhase {
    LQ_XTENSA_FRESH,LQ_XTENSA_REALIZED,LQ_XTENSA_READY,LQ_XTENSA_CLOSING,
    LQ_XTENSA_OWNER_CLOSED,LQ_XTENSA_CPU_RETIRED,LQ_XTENSA_CPU_RELEASED,LQ_XTENSA_FAILED
} LqTcgXtensaInstancePhase;
/* Initialized direct-owner runtime, constructing thread/BQL. Copies CPU
 * metadata and host, never retains descriptor storage. Realize/attach remain
 * explicit. A partial native failure stays owned/FAILED, not freed/reused. */
LqTcgXtensaInstance *lq_tcg_xtensa_instance_new(Object *,const char *,const void *,size_t,unsigned,const LqCpuHost *,Error **);
int lq_tcg_xtensa_instance_realize(LqTcgXtensaInstance *,Error **);
int lq_tcg_xtensa_instance_discard_fresh(LqTcgXtensaInstance **);
/* Same constructing owner outside BQL; callbacks are not reentrant. */
int lq_tcg_xtensa_instance_attach(LqTcgXtensaInstance *);
int lq_tcg_xtensa_instance_map(LqTcgXtensaInstance *,uint32_t,uint32_t,void *,unsigned);
int lq_tcg_xtensa_instance_run(LqTcgXtensaInstance *,uint64_t,LqTcgXtensaRunResult *);
int lq_tcg_xtensa_instance_reset(LqTcgXtensaInstance *,LqReset);
int lq_tcg_xtensa_instance_set_irq(LqTcgXtensaInstance *,unsigned,bool);
int lq_tcg_xtensa_instance_get_reg(LqTcgXtensaInstance *,unsigned,uint64_t *,unsigned *);
int lq_tcg_xtensa_instance_set_reg(LqTcgXtensaInstance *,unsigned,uint64_t);
int lq_tcg_xtensa_instance_debug(LqTcgXtensaInstance *,uint32_t,void *,size_t,bool);
int lq_tcg_xtensa_instance_invalidate(LqTcgXtensaInstance *,uint32_t,size_t);
int lq_tcg_xtensa_instance_cycles(LqTcgXtensaInstance *,uint64_t *);
int lq_tcg_xtensa_instance_breakpoint(LqTcgXtensaInstance *,uint32_t,bool);
int lq_tcg_xtensa_instance_watchpoint(LqTcgXtensaInstance *,uint32_t,uint32_t,unsigned,bool);
#ifdef LQEMU_XTENSA_CLOCK_EXPERIMENT
#include "lqemu/cpu_idle.h"
#include "clock_capture.h"
int lq_tcg_xtensa_instance_native_hold(LqTcgXtensaInstance *,bool);
int lq_tcg_xtensa_instance_native_sync(LqTcgXtensaInstance *);
int lq_tcg_xtensa_instance_native_idle(LqTcgXtensaInstance *,uint64_t,LqCpuIdleResult *);
int lq_tcg_xtensa_instance_clock(LqTcgXtensaInstance *,LqCpuClockState *);
int lq_tcg_xtensa_instance_idle_query(LqTcgXtensaInstance *,LqCpuIdleState *);
/* Firmware epochs on a retained core. Close drains requests and tracked map
 * receipts, cancels architectural producers and clears callbacks; CPU/AS and
 * rational time remain alive. Exclude ALL old handle users before re-open.
 * Open restores cold architectural state, never QEMU pointers or clock time.
 * time op: 0 read-only, 1 completed join, 2 unbound completed begin. */
int lq_tcg_xtensa_instance_epoch_close(LqTcgXtensaInstance *);
int lq_tcg_xtensa_instance_epoch_open(LqTcgXtensaInstance *,const LqCpuHost *);
int lq_tcg_xtensa_instance_service_time(LqTcgXtensaInstance *,unsigned,LqTcgClockSample *);
int lq_tcg_xtensa_instance_service_drain(LqTcgXtensaInstance *);
#endif
/* Only cross-thread operation; instance/gate storage outlives ALL callers. */
bool lq_tcg_xtensa_instance_request_exit(LqTcgXtensaInstance *);
/* Irreversible per-instance closure: stop admission, drain requests, detach
 * maps with tracked finalizers, quiesce CPU and retire AS. Buffer/host leases
 * remain through try_dispose success, including on retries/errors. No wait
 * under BQL. Stop owner only after every owned instance has closed its AS. */
int lq_tcg_xtensa_instance_close_owner(LqTcgXtensaInstance *);
int lq_tcg_xtensa_instance_stop_owner(LqTcgXtensaInstance *);
/* Same owner/outside BQL, ALL handle users excluded (even late refusals).
 * EAGAIN waits for RCU; EBUSY can mean external references. Clears slot only
 * after CPU, map storage and graph retirement. No global shutdown/unload. */
int lq_tcg_xtensa_instance_try_dispose(LqTcgXtensaInstance **);
LqTcgXtensaInstancePhase lq_tcg_xtensa_instance_phase(const LqTcgXtensaInstance *);
LqTcgXtensaCore *lq_tcg_xtensa_instance_core(LqTcgXtensaInstance *);
#endif
