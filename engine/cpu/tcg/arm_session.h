/* Internal service/session boundary. No public backend capability change.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_SESSION_H
#define LQEMU_TCG_ARM_SESSION_H
#include "arm_instance.h"
typedef struct LqTcgArmSession LqTcgArmSession;
typedef int (*LqTcgArmSessionCall)(LqTcgArmInstance *,void *);
/* Owner outside BQL, excluding all legacy instance users and foreign native
 * clock/debug/device/memory producers. Park the initial anonymous binding;
 * EAGAIN retains old backing/host until tracked mapping reclamation completes.
 * No CPU/core/AS destruction or native runtime restart. */
int lq_tcg_arm_session_prepare(LqTcgArmInstance *);
/* Same realized CPU/profile and owner thread. Opens only a dormant binding.
 * Copies host callbacks, leaves firmware/map/reset to the caller. Refusal
 * preserves *out. One live session per instance; peers are independent. */
int lq_tcg_arm_session_open(LqTcgArmInstance *,const LqCpuHost *,LqTcgArmSession **);
/* Serialized owner, outside BQL. Selects/restores the CPU context; forbids
 * reentry across sessions. The callback must return outside BQL and must not
 * retain the borrowed instance or call raw request_exit from another thread. */
int lq_tcg_arm_session_call(LqTcgArmSession *,LqTcgArmSessionCall,void *);
/* Only concurrent session operation. Caller retains the session handle
 * through ALL callers, including rejected late calls. Closed old handles
 * cannot request exit on a later binding of the same physical CPU. */
bool lq_tcg_arm_session_request_exit(LqTcgArmSession *);
/* Owner outside BQL, other mutators/producers excluded. Fences admission,
 * waits nonblocking for admitted requests and tracked mappings; EAGAIN keeps
 * the session/backing/host live. Success leaves a closed tombstone and a
 * dormant reusable CPU; the peer and native service are not destroyed. */
int lq_tcg_arm_session_close(LqTcgArmSession *);
/* Caller must additionally exclude ALL handle users, including rejected late
 * requesters, before release. Closed only, owner, idempotent NULL handle.
 * Storage is not recycled while an old handle may still be referenced. */
int lq_tcg_arm_session_release(LqTcgArmSession **);
#endif
