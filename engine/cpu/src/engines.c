/* Os mecanismos de execução desta compilação (lq_cpu_engine). SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/cpu.h"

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
