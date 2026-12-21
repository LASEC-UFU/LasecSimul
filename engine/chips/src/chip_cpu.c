/* Owned descriptor CPU copy. SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/chip_cpu.h"
#include <string.h>
bool lq_chip_cpu_config(const void *image, size_t size, LqChipCpuConfig *out)
{
    if (!out) return false;
    LqChipView view;
    if (!lq_chip_open(&view,image,size)) return false;
    const uint8_t *record=lq_chip_record(&view,LQ_CHIP_CPU,0);
    const char *model=lq_chip_string(&view,lq_chip_word(record,0));
    const char *architecture=lq_chip_string(&view,lq_chip_word(record,1));
    LqChipCpuConfig config={0};
    if (strlen(model)>=sizeof(config.model) || strlen(architecture)>=sizeof(config.architecture)) return false;
    memcpy(config.model,model,strlen(model));memcpy(config.architecture,architecture,strlen(architecture));
    config.format=view.version;config.reset_hz=lq_chip_word(record,2);config.external_irqs=lq_chip_word(record,3);
    config.priority_bits=view.version>=3 ? lq_chip_word(record,4) : 0;
    *out=config;return true;
}
