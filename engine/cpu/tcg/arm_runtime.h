/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_RUNTIME_H
#define LQEMU_TCG_ARM_RUNTIME_H
#include "lqemu/cpu.h"
#include "qemu/typedefs.h"
typedef struct LqTcgArmRuntime LqTcgArmRuntime;
typedef struct LqTcgArmInstance LqTcgArmInstance;
typedef int (*LqTcgArmRuntimeCall)(LqTcgArmInstance *,void *);
/* Private factory bridge, fixed single-runtime native profile. New copies
 * descriptor/host without initializing QEMU. Start binds the caller as CPU
 * owner, creates its IO thread and parks the native fiber before guest code.
 * A failed start retains the handle for close. Refusals preserve *out.
 * All calls except request_exit are serialized on the start caller, outside
 * BQL. Callbacks run there between native pairs, outside BQL; they must return
 * outside BQL and not close/destroy/rebind the borrowed instance.
 * Close may return a retry/error with *slot retained; success clears it.
 * The handle must outlive ALL API users, including rejected exit requests.
 * No restart/unload or public LqCpuEngine registration is authorized. */
int lq_tcg_arm_runtime_new(const void *,size_t,const LqCpuHost *,LqTcgArmRuntime **);
int lq_tcg_arm_runtime_start(LqTcgArmRuntime *);
int lq_tcg_arm_runtime_call(LqTcgArmRuntime *,LqTcgArmRuntimeCall,void *);
bool lq_tcg_arm_runtime_request_exit(LqTcgArmRuntime *);
int lq_tcg_arm_runtime_close(LqTcgArmRuntime **);
/* Inventory-bound native RR hook; ordinary runtimes use native execution. */
int lq_tcg_arm_runtime_exec(CPUState *);
#endif
