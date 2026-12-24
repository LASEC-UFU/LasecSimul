/* Os mecanismos de execução desta compilação (lq_cpu_engine). SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/cpu.h"
#include "lqemu/cpu_checked.h"

#include <string.h>

#ifdef LQEMU_WITH_TEST_CPU
#include "../test/lqemu_test_cpu.h"
#endif

static const LqCpuEngine *const engines[] = {
#ifdef LQEMU_WITH_TEST_CPU
    &lq_cpu_engine_test,
#endif
    NULL,
};

const LqCpuEngine *lq_cpu_engine(const char *name)
{
    for (size_t i = 0; name && engines[i]; i++) {
        if (strcmp(engines[i]->name, name) == 0 && engines[i]->api_version == LQ_CPU_API_VERSION) {
            return engines[i];
        }
    }
    return NULL;
}

#ifdef LQEMU_WITH_TCG_ARM_CHECKED
extern const LqCpuEngineChecked lq_cpu_engine_tcg_arm_checked;
#endif
#ifdef LQEMU_WITH_AVR_CHECKED_EXPERIMENT
extern const LqCpuEngineChecked lq_cpu_engine_avr_checked;
#endif
#ifdef LQEMU_WITH_TCG_XTENSA_CHECKED
extern const LqCpuEngineChecked lq_cpu_engine_tcg_xtensa_checked;
#endif
const LqCpuEngineChecked *lq_cpu_engine_checked(const char *name,uint32_t version)
{
    if(!name || version!=LQ_CPU_CHECKED_API_VERSION)return NULL;
#ifdef LQEMU_WITH_TCG_XTENSA_CHECKED
    if(!strcmp(name,lq_cpu_engine_tcg_xtensa_checked.name))return &lq_cpu_engine_tcg_xtensa_checked;
#endif
#ifdef LQEMU_WITH_AVR_CHECKED_EXPERIMENT
    if(!strcmp(name,lq_cpu_engine_avr_checked.name))return &lq_cpu_engine_avr_checked;
#endif
#ifdef LQEMU_WITH_TCG_ARM_CHECKED
    if(!strcmp(name,lq_cpu_engine_tcg_arm_checked.name) &&
       lq_cpu_engine_tcg_arm_checked.api_version==version)return &lq_cpu_engine_tcg_arm_checked;
#endif
    return NULL;
}
