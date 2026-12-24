/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "target/xtensa/cpu.h"
#include "xtensa_map.h"
int lq_tcg_xtensa_map_policy(CPUState *cpu,uint32_t address,uint32_t physical,int size,MMUAccessType kind,unsigned *access,uint32_t *page_size)
{
    unsigned needed=kind==MMU_INST_FETCH?4:kind==MMU_DATA_STORE?2:1;
    if(lq_tcg_host_map_permissions(cpu,physical,MAX(size,1),needed,access,page_size))return 0;
    return kind==MMU_INST_FETCH?INST_FETCH_PROHIBITED_CAUSE:kind==MMU_DATA_STORE?STORE_PROHIBITED_CAUSE:LOAD_PROHIBITED_CAUSE;
}
