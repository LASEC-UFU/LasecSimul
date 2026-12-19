/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "target/arm/cpu.h"
#include "target/arm/internals.h"
#include "target/arm/cpu-features.h"
#include "qemu/main-loop.h"
#include "arm_system.h"

int lq_tcg_arm_system_write(CPUState *cpu, unsigned system_reg, uint32_t value)
{
    if (!cpu || current_cpu != cpu || !qemu_cpu_is_self(cpu) ||
        !bql_locked() || qatomic_read(&cpu->running) ||
        !object_dynamic_cast(OBJECT(cpu), TYPE_ARM_CPU)) {
        return -EINVAL;
    }
    ARMCPU *arm=ARM_CPU(cpu);
    CPUARMState *env=&arm->env;
    if (!arm_feature(env,ARM_FEATURE_M) || !arm_feature(env,ARM_FEATURE_V7) ||
        !arm_feature(env,ARM_FEATURE_M_MAIN) || arm_feature(env,ARM_FEATURE_V8) ||
        env->v7m.secure || !env->nvic) {
        return -ENOTSUP;
    }
    switch (system_reg) {
    case LQ_ARM_MSP:
    case LQ_ARM_PSP:
        *arm_v7m_get_sp_ptr(env,false,true,system_reg==LQ_ARM_PSP)=value&~3u;
        break;
    case LQ_ARM_PRIMASK: env->v7m.primask[M_REG_NS]=value&1u; break;
    case LQ_ARM_BASEPRI: env->v7m.basepri[M_REG_NS]=value&0xffu; break;
    case LQ_ARM_FAULTMASK: env->v7m.faultmask[M_REG_NS]=value&1u; break;
    case LQ_ARM_CONTROL: {
        uint32_t main_sp=*arm_v7m_get_sp_ptr(env,false,true,false);
        uint32_t process_sp=*arm_v7m_get_sp_ptr(env,false,true,true);
        uint32_t selected=value&3u;
        if (env->v7m.exception) {
            selected=(selected&~2u)|(env->v7m.control[M_REG_NS]&2u);
        }
        env->v7m.control[M_REG_NS]=(env->v7m.control[M_REG_NS]&~3u)|selected;
        env->v7m.control[M_REG_S]=(env->v7m.control[M_REG_S]&~4u)|
            (cpu_isar_feature(aa32_vfp_simd,arm) ? value&4u : 0);
        bool process=!env->v7m.exception && (selected&2u);
        env->regs[13]=process ? process_sp : main_sp;
        env->v7m.other_sp=process ? main_sp : process_sp;
        break;
    }
    default: return -ENOENT;
    }
    arm_rebuild_hflags(env);
    return 0;
}
