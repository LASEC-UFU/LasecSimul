/* Replace only the upstream unimplemented M-system setter in the composed
 * ARM dispatcher. Its existing enum and readers stay in their original unit.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "arm_system.h"
static int arm_gdb_set_m_systemreg(CPUState *cpu, uint8_t *bytes, int reg)
{
    unsigned system_reg;
    switch (reg) {
    case M_SYSREG_MSP: system_reg=LQ_ARM_MSP; break;
    case M_SYSREG_PSP: system_reg=LQ_ARM_PSP; break;
    case M_SYSREG_PRIMASK: system_reg=LQ_ARM_PRIMASK; break;
    case M_SYSREG_CONTROL: system_reg=LQ_ARM_CONTROL; break;
    case M_SYSREG_BASEPRI: system_reg=LQ_ARM_BASEPRI; break;
    case M_SYSREG_FAULTMASK: system_reg=LQ_ARM_FAULTMASK; break;
    default: return 0;
    }
    return lq_tcg_arm_system_write(cpu,system_reg,ldl_p(bytes))==0 ? 4 : 0;
}
