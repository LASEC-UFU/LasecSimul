/* PMSAv7 storage is private to a permanently retired M-profile CPU.
 * Called for release only after coordinated I/O/owner stop and RCU completion.
 * CPU object, NVIC, device tree and RAM remain owned elsewhere.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "sysemu/cpus.h"

size_t lqemu_arm_mpu_storage(CPUState *cs, bool release)
{
    ARMCPU *cpu = ARM_CPU(cs);
    CPUARMState *env = &cpu->env;
    if (!arm_feature(env, ARM_FEATURE_M) || !arm_feature(env, ARM_FEATURE_V7) ||
        !arm_feature(env, ARM_FEATURE_PMSA) || arm_feature(env, ARM_FEATURE_V8) ||
        cpu->pmsav7_dregion > 255) return SIZE_MAX;
    unsigned present = !!env->pmsav7.drbar + !!env->pmsav7.drsr + !!env->pmsav7.dracr;
    if ((present != 0 && present != 3) || (present && !cpu->pmsav7_dregion)) return SIZE_MAX;
    size_t bytes = present * cpu->pmsav7_dregion * sizeof(uint32_t);
    if (release) {
        assert(bql_locked() && !cs->running && cs->stopped && !qdev_is_realized(DEVICE(cs)));
        assert(!cs->cpu_ases && !cs->as && !cs->cpu_ases_count && !cs->tb_jmp_cache);
        assert(cpu_work_list_empty(cs));
        g_clear_pointer(&env->pmsav7.drbar, g_free);
        g_clear_pointer(&env->pmsav7.drsr, g_free);
        g_clear_pointer(&env->pmsav7.dracr, g_free);
    }
    return bytes;
}
