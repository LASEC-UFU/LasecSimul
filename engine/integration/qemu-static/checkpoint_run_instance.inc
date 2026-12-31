/* Inside instance owner after checkpoint API. SPDX-License-Identifier: GPL-3.0-or-later */
#include "checkpoint_run_receipt.h"
int lq_test_checkpoint_instance_sample(LqTcgArmInstance *in,LqTestCheckpointRunReceipt *out)
{
    int status=operation_begin(in);if(status)return status;
    status=checkpoint_state(in,&out->current);
    if(!status){CPUARMState *env=&ARM_CPU(in->cpu)->env;
        memcpy(out->regs,env->regs,sizeof(out->regs));out->xpsr=xpsr_read(env);
        out->pending=qatomic_read(&in->cpu->interrupt_request);}
    bql_unlock();return status;
}
