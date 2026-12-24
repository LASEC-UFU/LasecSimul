/* Composed after native tb-maint.c. SPDX-License-Identifier: GPL-3.0-or-later */
#include "xtensa_retire.h"
#include "qemu/main-loop.h"
#include "sysemu/cpus.h"
static void xtensa_count_tb(void *pointer,uint32_t hash,void *opaque)
{++*(unsigned *)opaque;}
int lq_tcg_xtensa_retired_tb_flush(CPUState *cpu)
{
    if(!cpu || !bql_locked())return -EINVAL;
    if(current_cpu || !lq_tcg_xtensa_owner_retired() || !lq_tcg_xtensa_core_owned(cpu) ||
       cpu->running || !cpu->stopped || !cpu_work_list_empty(cpu) || cpu->as ||
       cpu->cpu_ases || cpu->cpu_ases_count)return -EBUSY;
    unsigned before=0,after=0;qht_iter(&tb_ctx.htable,xtensa_count_tb,&before);
    uint32_t serial=qatomic_read(&tb_ctx.tb_flush_count);
    do_tb_flush(cpu,RUN_ON_CPU_HOST_INT(serial));
    qht_iter(&tb_ctx.htable,xtensa_count_tb,&after);
    g_assert(!after && qatomic_read(&tb_ctx.tb_flush_count)==(uint32_t)(serial+1));
    printf("XTENSA TB before=%u after=%u\n",before,after);return 0;
}
