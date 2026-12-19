/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_SYSTEM_H
#define LQEMU_TCG_ARM_SYSTEM_H
#include "qemu/typedefs.h"
#include <stdint.h>

enum LqArmSystemRegister {
    LQ_ARM_MSP=8, LQ_ARM_PSP=9, LQ_ARM_PRIMASK=16,
    LQ_ARM_BASEPRI=17, LQ_ARM_FAULTMASK=19, LQ_ARM_CONTROL=20,
};
/* Debug writes for non-secure ARMv7-M Main, excluding v8-M. Caller owns a
 * live, initialized CPU/NVIC, on its CPU owner under BQL between slices.
 * Debugger access can restore privilege from unprivileged Thread mode.
 * CONTROL.SPSEL remains write-ignored in Handler mode, as on v7-M.
 */
int lq_tcg_arm_system_write(CPUState *cpu, unsigned system_reg, uint32_t value);
#endif
