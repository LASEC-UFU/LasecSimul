/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/intc/armv7m_nvic.h"
#include "arm_core_chip.h"
#include "lqemu/chip_cpu.h"
int lq_tcg_arm_core_config_image(const void *image, size_t size, LqTcgArmCoreConfig *out)
{
    if (!out) return -EINVAL;
    LqChipCpuConfig config;
    if (!lq_chip_cpu_config(image,size,&config)) return -EBADMSG;
    if (config.format<3) return -EPROTONOSUPPORT;
    const char *model = !strcmp(config.model,"cortex-m4f") && !strcmp(config.architecture,"armv7em") ? "cortex-m4f" :
                        !strcmp(config.model,"cortex-m3") && !strcmp(config.architecture,"armv7m") ? "cortex-m3" : NULL;
    if (!model) return -ENOTSUP;
    if (!config.priority_bits || config.priority_bits<3 || config.priority_bits>8 ||
        config.external_irqs>NVIC_MAX_VECTORS-NVIC_INTERNAL_VECTORS) return -ENOTSUP;
    LqTcgArmCoreConfig candidate={model,config.reset_hz,config.external_irqs,config.priority_bits};
    *out=candidate;return 0;
}
int lq_tcg_arm_core_realize_image(LqTcgArmCore *core, const void *image, size_t size, Error **errp)
{
    LqTcgArmCoreConfig config;
    int status=lq_tcg_arm_core_config_image(image,size,&config);
    if (status) {error_setg(errp,"invalid/unsupported ARM descriptor CPU profile (%d)",status);return status;}
    return lq_tcg_arm_core_realize(core,&config,errp);
}
