/* Appended privately after the checked engine's ordinary run dispatcher.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "irq_run_receipt.h"
int lq_test_irq_instance_sample(LqTcgArmInstance *,LqTestIrqRunReceipt *);
static int irq_sample_dispatch(LqTcgArmInstance *in,void *opaque)
{return lq_test_irq_instance_sample(in,opaque);}
int lq_test_irq_run_receipt(LqCpu *cpu,uint64_t budget,uint32_t size,LqTestIrqRunReceipt *out)
{
    if(!out || size!=sizeof(*out))return -EINVAL;
    Call call={.op=RUN,.value=budget};int status=invoke(cpu,&call);
    if(status<0)return status;
    LqTestIrqRunReceipt next={.struct_size=sizeof(next),.version=1,.run=call.run};
    next.sample_status=lq_tcg_arm_runtime_call(cpu->runtime,irq_sample_dispatch,&next);
    /* Guest execution already happened. A sampling failure is an explicit
     * receipt field, never disguised as a refusal to execute the run. */
    *out=next;return status;
}
