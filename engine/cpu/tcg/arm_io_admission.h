/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_IO_ADMISSION_H
#define LQEMU_TCG_ARM_IO_ADMISSION_H
#include "arm_instance.h"
#include "lqemu/cpu_io_admission.h"
int lq_tcg_arm_io_admission_get(LqTcgArmInstance *,LqCpuIoAdmissionState *);
int lq_tcg_arm_io_admission_configure(LqTcgArmInstance *,const LqCpuIoAdmissionConfig *,LqCpuIoAdmissionState *);
bool lq_tcg_arm_io_admission_enabled(LqTcgArmInstance *);
#endif
