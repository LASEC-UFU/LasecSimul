/* Native service ownership, separate from a firmware session.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_SERVICE_H
#define LQEMU_TCG_ARM_SERVICE_H
#include "arm_core.h"
#include "arm_session.h"
#include "../include/lqemu/cpu_service.h"
#include "../include/lqemu/cpu_service_time.h"
bool lq_tcg_arm_service_active(void);
bool lq_tcg_arm_service_admit(const LqTcgArmCoreConfig *);
/* I/O/BQL while constructing this service's current core only. Other
 * registered CPUs must be its already realized M4 peers, not running. */
bool lq_tcg_arm_service_failed_build(const LqTcgArmCore *,CPUState *);
int lq_tcg_arm_service_exec(CPUState *);
bool lq_tcg_arm_service_as_owner(CPUState *);
bool lq_tcg_arm_service_terminal(CPUState *);
int lq_tcg_arm_service_split_threads(CPUState *);
int lq_tcg_arm_service_new(const LqCpuServiceInfo *,LqCpuService **);
int lq_tcg_arm_service_start(LqCpuService *);
int lq_tcg_arm_service_close(LqCpuService **);
int lq_tcg_arm_service_time(LqCpuService *,uint32_t,LqCpuServiceTimeSample *);
int lq_tcg_arm_service_join(LqCpuService *,uint32_t,LqCpuServiceTimeSample *);
int lq_tcg_arm_service_begin(LqCpuService *,LqCpuServiceTimeSample *);
int lq_tcg_arm_service_bind(LqCpuService *,unsigned,const LqCpuHost *,LqTcgArmSession **);
void lq_tcg_arm_service_unbind(LqCpuService *,unsigned);
#endif
