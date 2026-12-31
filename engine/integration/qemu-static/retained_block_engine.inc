/* Appended to engine after public dispatch. SPDX-License-Identifier: GPL-3.0-or-later */
#include "retained_block.h"
int lq_test_retained_instance(LqTcgArmInstance *,uint32_t,uint64_t,uint64_t,LqRetainedReceipt *);
typedef struct RetainedCall {uint32_t operation;uint64_t token,accepted;LqRetainedReceipt result;} RetainedCall;
static int retained_dispatch(LqTcgArmInstance *in,void *opaque)
{RetainedCall *c=opaque;return lq_test_retained_instance(in,c->operation,c->token,c->accepted,&c->result);}
int lq_test_retained_block(LqCpu *cpu,uint32_t operation,uint64_t token,uint64_t accepted,uint32_t size,LqRetainedReceipt *out)
{
    if(!cpu || !out || size!=sizeof(*out) || !token || operation<LQ_RETAIN_SEAL || operation>LQ_RETAIN_DISCARD)return -EINVAL;
    if(!cpu->ready)return -EBUSY;
    RetainedCall c={.operation=operation,.token=token,.accepted=accepted};
    int status=lq_tcg_arm_runtime_call(cpu->runtime,retained_dispatch,&c);
    if(!status)*out=c.result;return status;
}
