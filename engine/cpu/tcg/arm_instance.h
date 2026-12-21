/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_INSTANCE_H
#define LQEMU_TCG_ARM_INSTANCE_H
#include "arm_core.h"
#include "arm_run.h"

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
} LqTcgArmInstancePhase;

/* Initialized native runtime, BQL, before creating its bootstrap CPU. Copies
 * descriptor CPU metadata and host callbacks, never descriptor storage.
 * new owns a fresh QOM core; realize is separate so failed native realization
 * remains explicitly owned. Preflight refusal stays FRESH; a partially failed
 * native realization becomes FAILED and is retained, not silently freed.
 * Rollback covers early failures before native AS/vCPU creation; later
 * partial-realization rollback/runtime restart remain unimplemented.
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

/* Owner/BQL, no active slice. Caller stops other device, memory and lifecycle
 * producers and detaches foreign clock/timer bindings. Irreversible: closes
 * admission first, then drains the gate, detaches mappings, applies pending
 * CPU work, quiesces devices and schedules AS retirement. Retry EAGAIN/EBUSY
 * outside BQL. READY is never restored after closure starts. */
int lq_tcg_arm_instance_close_owner(LqTcgArmInstance *);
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
