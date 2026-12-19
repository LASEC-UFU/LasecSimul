/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "target/arm/cpu.h"
#include "target/arm/cpu-features.h"
#include "hw/arm/armv7m.h"
#include "hw/irq.h"
#include "hw/resettable.h"
#include "exec/breakpoint.h"
#include "qemu/main-loop.h"
#include "sysemu/cpu-timers.h"
#include "sysemu/replay.h"
#include "arm_reset.h"

int lq_tcg_arm_reset(LqTcgArmRunner *runner, LqReset kind)
{
    LqTcgHostIo *io = runner ? runner->io : NULL;
    CPUState *cpu = io ? io->cpu : NULL;
    if (!cpu || current_cpu != cpu || !qemu_cpu_is_self(cpu) || !bql_locked() ||
        qatomic_read(&cpu->running) || io->active ||
        (kind != LQ_RESET_POWER && kind != LQ_RESET_SYSTEM) ||
        icount_enabled() != ICOUNT_PRECISE || replay_mode != REPLAY_MODE_NONE ||
        cpu->icount_budget < 0 || cpu->icount_extra < 0 ||
        (uint64_t)cpu->icount_budget != (uint64_t)cpu->neg.icount_decr.u16.low + cpu->icount_extra) {
        return -EINVAL;
    }
    if (!object_dynamic_cast(OBJECT(cpu), TYPE_ARM_CPU)) {
        return -ENOTSUP;
    }
    ARMCPU *arm = ARM_CPU(cpu);
    CPUARMState *env = &arm->env;
    if (!arm_feature(env, ARM_FEATURE_M) || !arm_feature(env, ARM_FEATURE_V7) ||
        !arm_feature(env, ARM_FEATURE_M_MAIN) || arm_feature(env, ARM_FEATURE_V8) ||
        !env->nvic || cpu_isar_feature(aa32_ras, arm)) {
        return -ENOTSUP;
    }
    NVICState *nvic = env->nvic;
    Object *parent = OBJECT(nvic)->parent;
    if (!parent || !object_dynamic_cast(parent, TYPE_ARMV7M)) {
        return -ENOTSUP;
    }
    ARMv7MState *system = ARMV7M(parent);
    if (!DEVICE(parent)->realized || system->cpu != arm || &system->nvic != nvic ||
        !DEVICE(nvic)->realized || !DEVICE(&system->systick[M_REG_NS])->realized ||
        !DEVICE(&system->dwt)->realized || nvic->num_irq < NVIC_INTERNAL_VECTORS ||
        nvic->num_irq > NVIC_MAX_VECTORS ||
        resettable_is_in_reset(OBJECT(cpu)) || resettable_is_in_reset(OBJECT(nvic)) ||
        resettable_is_in_reset(OBJECT(&system->systick[M_REG_NS])) ||
        resettable_is_in_reset(OBJECT(&system->dwt))) {
        return -ENOTSUP;
    }
    bool levels[NVIC_MAX_VECTORS - NVIC_INTERNAL_VECTORS] = {0};
    unsigned count = nvic->num_irq - NVIC_INTERNAL_VECTORS;
    for (unsigned i = 0; i < count; ++i) {
        levels[i] = nvic->vectors[i + NVIC_INTERNAL_VECTORS].level;
    }
    /* This is the boundary for old client requests. Requests published
     * afterwards remain set. Native exit/work flags are not overwritten.
     */
    qatomic_xchg(&runner->exit_requested, 0);
    resettable_reset(OBJECT(&system->systick[M_REG_NS]), RESET_TYPE_COLD);
    resettable_reset(OBJECT(&system->dwt), RESET_TYPE_COLD);
    resettable_reset(OBJECT(nvic), RESET_TYPE_COLD);
    nvic->lockup = NULL;
    cpu_reset(cpu);
    /* CPU reset clears low/extra; do not charge the discarded allowance. */
    cpu->icount_budget = 0;
    cpu->watchpoint_hit = NULL;
    CPUWatchpoint *wp;
    QTAILQ_FOREACH(wp, &cpu->watchpoints, entry) {
        wp->flags &= ~BP_WATCHPOINT_HIT;
    }
    for (unsigned i = 0; i < count; ++i) {
        if (levels[i]) {
            qemu_set_irq(qdev_get_gpio_in(DEVICE(parent), i), 1);
        }
    }
    io->granted = 0;
    io->mmio_exit = false;
    if (kind == LQ_RESET_POWER) {
        io->cycles = 0;
    }
    return 0;
}
