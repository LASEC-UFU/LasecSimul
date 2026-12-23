/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_INSTANCE_H
#define LQEMU_TCG_ARM_INSTANCE_H
#include "arm_core.h"
#include "arm_run.h"
#include "lqemu/time.h"
#include "lqemu/cpu_idle.h"

typedef struct LqTcgArmInstance LqTcgArmInstance;
typedef enum LqTcgArmInstancePhase {
    LQ_ARM_INSTANCE_FRESH,
    LQ_ARM_INSTANCE_REALIZED,
    LQ_ARM_INSTANCE_READY,
    LQ_ARM_INSTANCE_CLOSING,
    LQ_ARM_INSTANCE_OWNER_CLOSED,
    LQ_ARM_INSTANCE_CPU_RETIRED,
    LQ_ARM_INSTANCE_CPU_RELEASED,
    LQ_ARM_INSTANCE_FAILED,
    LQ_ARM_INSTANCE_SESSION_DRAINING,
    LQ_ARM_INSTANCE_DORMANT,
} LqTcgArmInstancePhase;

/* Initialized native runtime, BQL, before creating its bootstrap CPU. Copies
 * descriptor CPU metadata and host callbacks, never descriptor storage.
 * new owns a fresh QOM core; realize is separate so failed native realization
 * remains explicitly owned. Preflight refusal stays FRESH; a partially failed
 * native realization becomes FAILED and is retained, not silently freed.
 * Early failures can roll back before AS/vCPU creation. A realized CPU
 * with AS/vCPU and partially realized M4 core devices has a separate terminal
 * shutdown path, including a validated CPU handler failure before qdev success.
 * Incomplete unsupported CPU shapes/runtime restart remain unimplemented.
 */
LqTcgArmInstance *lq_tcg_arm_instance_new(Object *parent, const char *name,
    const void *image, size_t size, const LqCpuHost *host, Error **errp);
int lq_tcg_arm_instance_realize(LqTcgArmInstance *, Error **);
int lq_tcg_arm_instance_discard_fresh(LqTcgArmInstance **);
/* BQL, excludes all handle users. For FAILED realization before any CPU
 * object was created. Can detach once and return EBUSY for external graph
 * pins. Success frees instance/core, clears the handle and releases the
 * unused runtime reservation. Failures with a CPU remain owned/refused. */
int lq_tcg_arm_instance_rollback_empty(LqTcgArmInstance **);
/* Includes an allocated CPU only when native CPU realization never started.
 * Requires BQL and exclusion of all instance users; retry Busy outside BQL. */
int lq_tcg_arm_instance_rollback_unstarted(LqTcgArmInstance **);
/* Includes failed registered CPU before AS/vCPU creation. EAGAIN retains
 * the CPU until an RCU grace period; retry outside BQL, all users excluded. */
int lq_tcg_arm_instance_rollback_registered(LqTcgArmInstance **);

/* CPU owner under BQL, between pairs. Publishes the request gate only after
 * IO/runner/map initialization succeeds. No external mappings yet. */
int lq_tcg_arm_instance_attach(LqTcgArmInstance *);
/* Owner outside BQL; map borrows buffers until try_dispose succeeds, even
 * after CPU retirement. No unmap API: tracked closure covers every mapping.
 * run executes a complete native slice, retaining explicit native services.
 */
int lq_tcg_arm_instance_map(LqTcgArmInstance *, uint32_t, uint32_t, void *, unsigned);
int lq_tcg_arm_instance_run(LqTcgArmInstance *, uint64_t,
    int (*execute)(CPUState *), LqTcgArmRunResult *);
int lq_tcg_arm_instance_reset(LqTcgArmInstance *, LqReset);
uint64_t lq_tcg_arm_instance_cycles(const LqTcgArmInstance *);
bool lq_tcg_arm_instance_request_exit(LqTcgArmInstance *);

/* Checked backend operations, serialized on the owner outside BQL between
 * slices. Status is explicit; refusals preserve read/save outputs except
 * that save publishes the required size for a short buffer (-ENOSPC).
 * Debug memory never invokes MMIO. Save excludes mapped backing storage.
 * Restore retains the native/Core-bound transaction's clock, producer and
 * external-line preconditions; it never restores the whole board/queue. */
int lq_tcg_arm_instance_set_irq(LqTcgArmInstance *,unsigned,bool);
int lq_tcg_arm_instance_get_reg(LqTcgArmInstance *,unsigned,uint64_t *,unsigned *);
int lq_tcg_arm_instance_set_reg(LqTcgArmInstance *,unsigned,uint64_t);
int lq_tcg_arm_instance_debug_access(LqTcgArmInstance *,uint32_t,void *,size_t,bool);
int lq_tcg_arm_instance_breakpoint(LqTcgArmInstance *,uint32_t,bool);
int lq_tcg_arm_instance_watchpoint(LqTcgArmInstance *,uint32_t,uint32_t,unsigned,bool);
int lq_tcg_arm_instance_invalidate(LqTcgArmInstance *,uint32_t,size_t);
int lq_tcg_arm_instance_save(LqTcgArmInstance *,void *,size_t,size_t *);
int lq_tcg_arm_instance_load(LqTcgArmInstance *,const void *,size_t);
typedef struct LqTcgPtimerCore LqTcgPtimerCore;
typedef struct LqTcgPtimerHost LqTcgPtimerHost;
int lq_tcg_arm_instance_load_core(LqTcgArmInstance *,const void *,size_t,
    LqTcgPtimerCore *,const LqTcgPtimerHost *);
/* Exclusive native-queue provider profile. Hold automatic warp for its whole
 * execution lifetime; leave before close. Sync publishes completed own time
 * and immediately dispatches native virtual timers. Idle is caller bounded,
 * services the earliest native timer and updates elapsed cycles, not icount.
 * Other boards/clock writers/foreign timer bindings must be excluded. */
int lq_tcg_arm_instance_native_hold(LqTcgArmInstance *,bool);
int lq_tcg_arm_instance_native_sync(LqTcgArmInstance *);
int lq_tcg_arm_instance_frequency(LqTcgArmInstance *,uint64_t hz,bool change,LqClock *out,uint64_t *physical_hz);
/* Service owner/BQL. Immutable profile frequency is restored only between
 * unbound epochs; no time, phase or instruction counter is reset. */
uint64_t lq_tcg_arm_instance_clock_hz(const LqTcgArmInstance *);
int lq_tcg_arm_instance_restore_service_clock(LqTcgArmInstance *,uint64_t hz);
int lq_tcg_arm_instance_native_idle(LqTcgArmInstance *,uint64_t,uint64_t *,bool *);
int lq_tcg_arm_instance_idle_query(LqTcgArmInstance *,LqCpuIdleState *);
int lq_tcg_arm_instance_service_idle(LqTcgArmInstance *,uint64_t,uint64_t *,bool *);

/* Owner/BQL, no active slice. Caller stops other device, memory and lifecycle
 * producers and detaches foreign clock/timer bindings. Irreversible: closes
 * admission first, then drains the gate, detaches mappings, applies pending
 * CPU work, quiesces devices and schedules AS retirement. Retry EAGAIN/EBUSY
 * outside BQL. READY is never restored after closure starts. */
int lq_tcg_arm_instance_close_owner(LqTcgArmInstance *);
/* Failed graph prepared by prepare_failed before machine completion, with
 * validated CPU resources and AS/vCPU, with partially realized M4 devices.
 * Owner/BQL,
 * between native pairs, users/producers excluded. Initializes only shutdown
 * resources; never publishes READY, never permits guest execution. Then
 * normal permanent owner exit / try_dispose / terminal runtime shutdown.
 * No same-runtime CPU recreation after this path. */
int lq_tcg_arm_instance_close_failed_owner(LqTcgArmInstance *);
/* I/O/BQL before native machine-complete check and owner start. Retains and
 * detaches unrealized device roots, preserving CPU/AS/memory for owner close.
 * All handle users/producers excluded; never publishes a ready instance. */
int lq_tcg_arm_instance_prepare_failed(LqTcgArmInstance *);
/* Host/BQL after permanent owner exit. Caller also excludes ALL users of the
 * instance handle, including rejected late request_exit calls, before final
 * success. Advances CPU retirement, receipts, CPU release and tracked-map
 * reclamation, then disposes the graph and instance and clears *slot.
 * EAGAIN means callback progress is needed; EBUSY can mean external QOM pins.
 * Never wait under BQL. Buffers and instance storage stay live on refusal.
 * Does not release global RCU/TCG or the caller's backing buffers.
 */
int lq_tcg_arm_instance_try_dispose(LqTcgArmInstance **);
/* Borrowed lifecycle observations; all except request_exit are serialized
 * by the caller. A borrowed core is invalid after successful disposal. */
LqTcgArmInstancePhase lq_tcg_arm_instance_phase(const LqTcgArmInstance *);
LqTcgArmCore *lq_tcg_arm_instance_core(LqTcgArmInstance *);
#endif
