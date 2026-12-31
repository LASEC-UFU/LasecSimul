/* One owner call: ordinary run/sync then read the owner's completed counter.
 * No idle deadline scan, register snapshot or second runtime dispatch.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "run_account_receipt.h"
typedef struct RunAccountCall {Call call;uint64_t absolute_cycles;} RunAccountCall;
static int run_account_dispatch(LqTcgArmInstance *in,void *opaque)
{
    RunAccountCall *c=opaque;int status=dispatch(in,&c->call);
    if(status>=0)c->absolute_cycles=lq_tcg_arm_instance_cycles(in);
    return status;
}
int lq_test_run_account(LqCpu *cpu,uint64_t budget,uint32_t size,LqRunAccountReceipt *out)
{
    if(!cpu || !out || size!=sizeof(*out))return -EINVAL;
    if(!cpu->ready)return -EBUSY;
    RunAccountCall call={.call={.op=RUN,.value=budget}};
    const int status=lq_tcg_arm_runtime_call(cpu->runtime,run_account_dispatch,&call);
    if(status>=0){
        LqRunAccountReceipt next={.struct_size=sizeof(next),.version=1,.run=call.call.run,.absolute_cycles=call.absolute_cycles};
#ifdef LQ_RUN_ACCOUNT_CORRUPT
        ++next.absolute_cycles;
#endif
        *out=next;
    }
    return status;
}
