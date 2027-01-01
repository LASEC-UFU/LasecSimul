/* cpu_io_recompile is a replay of the same instruction, not a guest fault.
 * Its one restore supplies the precise PC/icount. Preserve the previous
 * syndrome only in the closed single M-profile context, without a live frame.
 * Actual transaction faults still perform their own architectural restore.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "owner_domain_io.h"
bool lq_test_owner_syndrome_capture(CPUState *cpu,uint32_t *value)
{
#if LQ_OWNER_SYNDROME
    if(!cpu || !value || current_cpu!=cpu || !qemu_cpu_is_self(cpu) ||
       !qatomic_read(&cpu->running) || first_cpu!=cpu || CPU_NEXT(cpu) ||
       arm_checkpoint || lq_live_memory_bound(cpu))return false;
    ARMCPU *arm=ARM_CPU(cpu);CPUARMState *env=&arm->env;
    if(!arm_feature(env,ARM_FEATURE_M) || !arm_feature(env,ARM_FEATURE_V7) ||
       !arm_feature(env,ARM_FEATURE_M_MAIN) || arm_feature(env,ARM_FEATURE_V8))return false;
    *value=env->exception.syndrome;return true;
#else
    return false;
#endif
}
void lq_test_owner_syndrome_restore(CPUState *cpu,uint32_t value)
{
    g_assert(cpu && current_cpu==cpu && qemu_cpu_is_self(cpu));
    ((ARMCPU*)cpu)->env.exception.syndrome=value;
    static __thread bool reported;
    if(!reported){fprintf(stderr,"ownerIoSyndrome=restored-across-recompile,one-icount-restore\n");reported=true;}
}
