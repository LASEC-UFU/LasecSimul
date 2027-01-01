/* Included after the private frame machinery in the existing CPU owner.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "owned_mmio_api.h"
#include "hw/irq.h"
static LqTcgArmInstance *owned_mmio_context(void)
{
    LqTcgArmInstance *in=lq_owned_mmio_current;
    if(!in || in->phase!=LQ_ARM_INSTANCE_READY || current_cpu!=in->cpu || !qemu_cpu_is_self(in->cpu) ||
       !bql_locked() || !qatomic_read(&in->cpu->running) || !in->io.active || !in->cpu->neg.can_do_io ||
       first_cpu!=in->cpu || CPU_NEXT(in->cpu) || arm_checkpoint || lq_live_memory_bound(in->cpu))return NULL;
    return in;
}
static int owned_mmio_irq(uint32_t line,uint32_t level)
{
    LqTcgArmInstance *in=owned_mmio_context();if(!in)return -EPERM;if(level>1)return -EINVAL;
    ARMCPU *arm=ARM_CPU(in->cpu);CPUARMState *env=&arm->env;
    if(!arm_feature(env,ARM_FEATURE_M) || !arm_feature(env,ARM_FEATURE_V7) ||
       !arm_feature(env,ARM_FEATURE_M_MAIN) || arm_feature(env,ARM_FEATURE_V8) || !env->nvic ||
       env->nvic->num_irq<NVIC_INTERNAL_VECTORS || line>=env->nvic->num_irq-NVIC_INTERNAL_VECTORS)return -ENOTSUP;
    Object *container=OBJECT(env->nvic)->parent;
    if(!container || !object_dynamic_cast(container,TYPE_ARMV7M) || !DEVICE(container)->realized || !DEVICE(env->nvic)->realized)return -ENOTSUP;
    ARMv7MState *system=ARMV7M(container);if(system->cpu!=arm || &system->nvic!=env->nvic)return -ENOTSUP;
#if !LQ_OWNED_SKIP_IRQ
    /* This is the same realized GPIO port used by the between-slice setter.
     * Unlike that public setter, the narrow capability admits this active
     * owner callback, just as a native device can update NVIC from MMIO. */
    qemu_set_irq(qdev_get_gpio_in(DEVICE(container),line),level!=0);
#endif
    return 0;
}
static int owned_mmio_limit(uint64_t remaining)
{
    LqTcgArmInstance *in=owned_mmio_context();if(!in)return -EPERM;
#if !LQ_OWNED_SKIP_LIMIT
    if(!lq_tcg_host_io_limit_remaining(&in->io,remaining))return -EINVAL;
#endif
    return 0;
}
const LqOwnedMmioApi *lq_test_owned_mmio_api(uint32_t version);
const LqOwnedMmioApi *lq_test_owned_mmio_api(uint32_t version)
{
    static const LqOwnedMmioApi api={sizeof(api),1,owned_mmio_irq,owned_mmio_limit};return version==1?&api:NULL;
}
