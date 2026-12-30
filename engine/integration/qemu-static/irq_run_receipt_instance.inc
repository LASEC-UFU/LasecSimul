/* Appended privately inside the real instance owner. No layout is copied.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "irq_run_receipt.h"
int lq_test_irq_instance_sample(LqTcgArmInstance *in,LqTestIrqRunReceipt *out)
{
    if(!in || !out || strcmp(in->config.model,"cortex-m4f") || in->session)return -ENOTSUP;
    LqCpuIdleState idle;int status=lq_tcg_arm_instance_idle_query(in,&idle);
    if(status)return status;
    status=operation_begin(in);if(status)return status;
    LqTestIrqRunReceipt next=*out;
    CPUARMState *env=&ARM_CPU(in->cpu)->env;
    memcpy(next.regs,env->regs,sizeof(next.regs));next.xpsr=xpsr_read(env);
    next.absolute_cycles=in->io.cycles;next.idle=idle;
    next.pending=qatomic_read(&in->cpu->interrupt_request);
    bql_unlock();*out=next;return 0;
}
