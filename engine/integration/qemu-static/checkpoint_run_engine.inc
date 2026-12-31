/* One runtime dispatch for begin/run/sample. Public operation guards remain.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "checkpoint_run_receipt.h"
#include "arm_checkpoint_api.h"
int lq_test_checkpoint_instance_sample(LqTcgArmInstance *,LqTestCheckpointRunReceipt *);
typedef struct CheckpointRunCall {
    LqCpuCheckpointConfig config;
    uint64_t budget;
    uint32_t prefix;
    LqTestCheckpointRunReceipt receipt;
} CheckpointRunCall;
static int checkpoint_run_dispatch(LqTcgArmInstance *in,void *opaque)
{
    CheckpointRunCall *call=opaque;LqTestCheckpointRunReceipt *r=&call->receipt;
    int status=lq_tcg_arm_checkpoint_call(in,call->prefix?LQ_ARM_CHECKPOINT_BEGIN_PREFIX:LQ_ARM_CHECKPOINT_BEGIN,&call->config,&r->opened);
    if(status)return status;
    r->stage=1;r->current=r->opened;
    Call run={.op=RUN,.value=call->budget};
#ifdef LQ_CHECKPOINT_RECEIPT_RUN_FAILURE
    r->run_status=-EIO;
#else
    r->run_status=dispatch(in,&run);
#endif
    r->stage=2;
    if(r->run_status>=0)r->run=run.run;
    r->sample_status=lq_test_checkpoint_instance_sample(in,r);
#ifdef LQ_CHECKPOINT_RECEIPT_SAMPLE_FAILURE
    r->sample_status=-EIO;
#endif
    if(!r->sample_status)r->stage=3;
#ifdef LQ_CHECKPOINT_RECEIPT_CORRUPT
    r->regs[7]^=1;
#endif
    /* Never report a post-begin error as an unchanged-output refusal. The
     * caller owns the live token even when guest execution/sample fails. */
    return 0;
}
int lq_test_checkpoint_run(LqCpu *cpu,const LqCpuCheckpointConfig *config,uint64_t budget,
    uint32_t prefix,uint32_t size,LqTestCheckpointRunReceipt *out)
{
    if(!cpu || !config || !out || size!=sizeof(*out) || prefix>1 || !budget || budget>1048576)return -EINVAL;
    if(!cpu->ready)return -EBUSY;
    CheckpointRunCall call={.config=*config,.budget=budget,.prefix=prefix,
        .receipt={.struct_size=sizeof(call.receipt),.version=1}};
    const int status=lq_tcg_arm_runtime_call(cpu->runtime,checkpoint_run_dispatch,&call);
    if(!status)*out=call.receipt;
    return status;
}
