/* End of inventory-bound native tb-maint.c: use its real private state.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "arm_retire_tcg.h"
#include "lqemu/rcu-lifecycle.h"
#include "sysemu/cpus.h"
#include "arm_service.h"

static void lq_tcg_retired_count_tb(void *pointer, uint32_t hash, void *opaque)
{
    ++*(unsigned *)opaque;
}

int lq_tcg_retired_tb_flush(CPUState *cpu)
{
    if (!cpu || !bql_locked()) return -EINVAL;
    if (!lqemu_inproc_vcpu_exited() || current_cpu || cpu->running || !cpu->stopped ||
        !cpu_work_list_empty(cpu) || cpu->as || cpu->cpu_ases || cpu->cpu_ases_count)
        return -EBUSY;
    if (!tcg_enabled() || ((first_cpu != cpu || CPU_NEXT(cpu)) && !lq_tcg_arm_service_terminal(cpu))) return -ENOTSUP;
    unsigned entries_before = 0, entries_after = 0;
    qht_iter(&tb_ctx.htable, lq_tcg_retired_count_tb, &entries_before);
    uint32_t before = qatomic_read(&tb_ctx.tb_flush_count);
    do_tb_flush(cpu, RUN_ON_CPU_HOST_INT(before));
    g_assert(qatomic_read(&tb_ctx.tb_flush_count) == (uint32_t)(before + 1));
    qht_iter(&tb_ctx.htable, lq_tcg_retired_count_tb, &entries_after);
    g_assert(entries_after == 0);
    const char *trace = getenv("LASECSIMUL_LQEMU_CORE_RETIRE_TRACE");
    if (trace && !strcmp(trace, "1")) fprintf(stderr,
        "[LQEMU_CORE_TB_RETIRE] before=%u after=%u\n", entries_before, entries_after);
    return 0;
}
