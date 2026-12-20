/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "target/arm/cpu.h"
#include "target/arm/cpu-features.h"
#include "hw/arm/armv7m.h"
#include "hw/resettable.h"
#include "qemu/main-loop.h"
#include "sysemu/cpu-timers.h"
#include "sysemu/replay.h"
#include "arm_systick.h"

static bool owner(CPUState *cpu)
{
    return cpu && current_cpu == cpu && qemu_cpu_is_self(cpu) && bql_locked() &&
           !qatomic_read(&cpu->running) && icount_enabled() == ICOUNT_PRECISE &&
           replay_mode == REPLAY_MODE_NONE;
}
void lq_tcg_arm_systick_init(LqTcgArmSystick *s)
{
    memset(s, 0, sizeof(*s));
    lq_tcg_ptimer_core_init(&s->route);
}
int lq_tcg_arm_systick_bind(LqTcgArmSystick *s, CPUState *cpu, const LqTcgPtimerHost *host)
{
    if (!s || s->cpu || !owner(cpu)) return -EINVAL;
    if (!object_dynamic_cast(OBJECT(cpu), TYPE_ARM_CPU)) return -ENOTSUP;
    ARMCPU *arm = ARM_CPU(cpu);
    CPUARMState *env = &arm->env;
    if (!arm_feature(env, ARM_FEATURE_M) || !arm_feature(env, ARM_FEATURE_V7) ||
        !arm_feature(env, ARM_FEATURE_M_MAIN) || arm_feature(env, ARM_FEATURE_V8) ||
        !env->nvic) return -ENOTSUP;
    Object *parent = OBJECT(env->nvic)->parent;
    if (!parent || !object_dynamic_cast(parent, TYPE_ARMV7M)) return -ENOTSUP;
    ARMv7MState *system = ARMV7M(parent);
    SysTickState *timer = &system->systick[M_REG_NS];
    if (!DEVICE(parent)->realized || system->cpu != arm || &system->nvic != env->nvic ||
        !DEVICE(env->nvic)->realized || !DEVICE(timer)->realized ||
        resettable_is_in_reset(OBJECT(cpu)) || resettable_is_in_reset(parent) ||
        resettable_is_in_reset(OBJECT(env->nvic)) || resettable_is_in_reset(OBJECT(timer))) return -ENOTSUP;
    int status = lq_tcg_ptimer_core_bind(&s->route, timer->ptimer, host);
    if (!status) s->cpu = cpu;
    return status;
}
int lq_tcg_arm_systick_unbind(LqTcgArmSystick *s)
{
    if (!s || !owner(s->cpu)) return -EINVAL;
    int status = lq_tcg_ptimer_core_unbind(&s->route);
    if (!status) s->cpu = NULL;
    return status;
}
