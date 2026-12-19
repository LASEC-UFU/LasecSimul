/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "target/arm/cpu.h"
#include "hw/intc/armv7m_nvic.h"
#include "hw/arm/armv7m.h"
#include "hw/irq.h"
#include "qemu/main-loop.h"
#include "arm_irq.h"

bool lq_tcg_arm_set_irq(CPUState *cpu, unsigned line, bool level)
{
    if (!cpu || current_cpu != cpu || !qemu_cpu_is_self(cpu) ||
        !bql_locked() || qatomic_read(&cpu->running) ||
        !object_dynamic_cast(OBJECT(cpu), TYPE_ARM_CPU)) {
        return false;
    }
    ARMCPU *arm = ARM_CPU(cpu);
    if (!arm_feature(&arm->env, ARM_FEATURE_M) || !arm->env.nvic ||
        arm->env.nvic->num_irq < NVIC_INTERNAL_VECTORS ||
        line >= arm->env.nvic->num_irq - NVIC_INTERNAL_VECTORS) {
        return false;
    }
    /* ARMv7M realizes the NVIC, then moves its anonymous GPIO group into
     * the container. Verify the relationship before using that public port.
     */
    Object *container = OBJECT(arm->env.nvic)->parent;
    if (!container || !object_dynamic_cast(container, TYPE_ARMV7M) ||
        !DEVICE(container)->realized || !DEVICE(arm->env.nvic)->realized) {
        return false;
    }
    ARMv7MState *system = ARMV7M(container);
    if (system->cpu != arm || &system->nvic != arm->env.nvic) {
        return false;
    }
    qemu_set_irq(qdev_get_gpio_in(DEVICE(container), line), level);
    return true;
}
