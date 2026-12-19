/* Appended to the retained ARM TLB helper unit; native fault delivery.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "arm_map.h"
G_NORETURN void lq_tcg_arm_map_permission_fault(CPUState *cpu, vaddr address,
                                               MMUAccessType access, int mmu_idx,
                                               uintptr_t ra)
{
    cpu_restore_state(cpu, ra);
    ARMMMUFaultInfo fault = {.type = ARMFault_Permission, .level = 1};
    arm_deliver_fault(ARM_CPU(cpu), address, access, mmu_idx, &fault);
}
