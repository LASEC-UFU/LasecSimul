/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_CORE_H
#define LQEMU_TCG_ARM_CORE_H
#include "qemu/typedefs.h"
#include <stdint.h>
#include <stdbool.h>

typedef struct LqTcgArmCore LqTcgArmCore;
typedef struct LqTcgArmRunner LqTcgArmRunner;
typedef struct LqTcgArmCoreConfig {
    const char *model;
    uint64_t clock_hz;
    unsigned external_irqs, priority_bits;
} LqTcgArmCoreConfig;

/* Internal bootstrap construction, not LqCpuEngine.create: initialized TCG
 * runtime, BQL held, during machine initialization before any CPU exists.
 * Uses a private address-space root and native ARMv7M core devices, without
 * the legacy STM32 SoC/board/peripheral model. Caller owns one reference in
 * addition to the parent's child reference, and retains it while realized.
 */
LqTcgArmCore *lq_tcg_arm_core_new(Object *parent, const char *name, Error **errp);
int lq_tcg_arm_core_realize(LqTcgArmCore *, const LqTcgArmCoreConfig *, Error **errp);
/* BQL, borrowed live core. Distinguishes preflight refusal from an attempted
 * native realization, including a partially failed graph. */
bool lq_tcg_arm_core_realization_started(const LqTcgArmCore *);
/* Failed native realization with no CPU object/list entry. BQL, all other
 * users/producers excluded. Detaches the empty graph, retains its devices
 * across reference-pin/callback refusals and clears *slot only after actual
 * disposal. Retry outside BQL, including deferred default-bus references.
 * This empty-graph path releases the unused-runtime reservation; rollback
 * wrappers may reach it after retiring a CPU that never started execution.
 * A failure with a CPU object is refused; it needs a later rollback phase. */
int lq_tcg_arm_core_rollback_empty(LqTcgArmCore **);
/* Failed ARMv7M realization with an allocated CPU whose own realization has
 * never started. Same exclusion/BQL/retry contract as rollback_empty. Refuses
 * any CPU for which native realization was entered, even if it failed. */
int lq_tcg_arm_core_rollback_unstarted(LqTcgArmCore **);
/* Also handles registered TCG CPU failures before AS/vCPU creation. BQL and
 * exclusion of all users/producers required. EAGAIN retains the CPU through
 * an RCU grace period; retry outside BQL. Later failures remain owned. */
int lq_tcg_arm_core_rollback_registered(LqTcgArmCore **);
/* Only a never-attempted fresh object can be discarded here. Realized or
 * partially failed realization retains its complete object graph and returns
 * -EBUSY. Remove caller-added memory mappings first. Full CPU retirement/
 * rollback remains separate, never implicit.
 */
int lq_tcg_arm_core_discard_unrealized(LqTcgArmCore *);
/* Owner under BQL between slices, after stopping all other users/producers.
 * Destroy the owned map registration first, even if it has no regions.
 * All native-warp hold scopes must have been left. Lowers the old CPU IRQ
 * input before disconnecting the retiring NVIC output.
 * The runner exit gate must already be closed/drained. Pending native CPU
 * work causes refusal; service it while the graph is still live and retry.
 * Cancels the SysTick timer, clears clock callbacks, removes the private
 * core overlays, IRQ outputs and their VMState/bus/reset registrations,
 * drains mapping commits,
 * then invalidates the runner's IO CPU binding. Idempotent for the same
 * owner/runner while CPU and core storage remain live. No CPU/AS/RCU/TCG
 * deallocation or partial-realization rollback; the graph stays retained,
 * with an explicit reference to each of the four unparented devices.
 */
int lq_tcg_arm_core_quiesce_devices(LqTcgArmCore *, LqTcgArmRunner *);
/* Failed M4 graph with AS/vCPU and validated complete CPU resources, even
 * when the CPU handler returned failure before qdev marked it realized.
 * Core devices may be partially realized. Borrow CPU under
 * BQL for shutdown only; never execute it or publish a normal-ready engine.
 * Quiesce runs on its owner/BQL with closed/drained gate and detached map. */
CPUState *lq_tcg_arm_core_failed_cpu(LqTcgArmCore *);
/* I/O/BQL before native machine-complete check/owner start, all users and
 * producers excluded. Detach unrealized bus/QOM roots with retained storage;
 * do not change the CPU AS/memory until owner quiescence. */
int lq_tcg_arm_core_prepare_failed(LqTcgArmCore *);
int lq_tcg_arm_core_quiesce_failed(LqTcgArmCore *, LqTcgArmRunner *);
/* Following device quiescence, on owner under BQL. Stops the private AS
 * listener, services its final queued commit before destroying slot storage,
 * and schedules native AS/storage reclamation. CPU/TCG/backing/root stay live.
 * Idempotent. No wait under BQL; receipt can be polled while core stays live.
 * Reclaimed means AS/storage callbacks finished, not every nested FlatView
 * callback or the complete graph. Never free the core before completion.
 */
int lq_tcg_arm_core_retire_address_spaces(LqTcgArmCore *);
bool lq_tcg_arm_core_address_spaces_reclaimed(const LqTcgArmCore *);
/* Host, after the owner fiber has returned permanently, all other users
 * stopped and AS reclamation complete. Under BQL, without current_cpu.
 * Flushes TB/code-region state, unregisters CPU/VMState/GDB and retires
 * CPU TLB/jump-cache storage; completion follows its RCU callbacks. Keeps
 * the CPU object and container alive. Does not retire global TCG storage.
 */
int lq_tcg_arm_core_retire_cpu(LqTcgArmCore *);
bool lq_tcg_arm_core_cpu_reclaimed(const LqTcgArmCore *);
/* After CPU completion, BQL held: releases private MPU storage and the CPU
 * object iff its only reference is the owned graph's parent. Idempotent.
 * Container/devices/backing stay live; the native runtime cannot be reused
 * to create another CPU after this bootstrap graph, even when first_cpu is
 * empty. A fresh DLL/runtime is still required until restart is implemented.
 */
int lq_tcg_arm_core_release_cpu(LqTcgArmCore *);
/* After CPU release, all other users/producers stopped, BQL held. Caller
 * first detaches its memory mappings. Caller-owned region wrappers/buffers
 * are reclaimed separately after their readers and callbacks finish.
 * Refuses external pins
 * on the container, devices, regions, input clocks and IRQs, including old
 * FlatViews whose RCU callbacks have not released device owners. The internal
 * memory link is temporarily removed/restored during preflight. No force-free
 * or wait under BQL. On success drops retained device references and caller/
 * parent container references, frees the container and clears *slot before
 * returning. slot must be external storage; do not use old borrowed pointers.
 * An already-NULL slot is idempotent. Global TCG/JIT, application backing,
 * restart and partially failed realization remain separate.
 */
int lq_tcg_arm_core_dispose(LqTcgArmCore **slot);
MemoryRegion *lq_tcg_arm_core_memory(LqTcgArmCore *);
CPUState *lq_tcg_arm_core_cpu(LqTcgArmCore *);
Clock *lq_tcg_arm_core_clock(LqTcgArmCore *);
#endif
