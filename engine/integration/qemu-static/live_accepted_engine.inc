/* Appended after both live dispatchers, in the existing CPU owner.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "live_accepted_state.h"
int lq_test_accepted_snapshot(LqTcgArmInstance *,bool,LqAcceptedResponse *);
typedef struct AcceptedCall {
    LqAcceptedRequest request;
    LqAcceptedResponse response;
} AcceptedCall;
static int accepted_dispatch(LqTcgArmInstance *in,void *opaque)
{
    AcceptedCall *c=opaque;const LqAcceptedRequest *r=&c->request;
    LqAcceptedResponse *out=&c->response;int rc;
    if(r->operation==LQ_ACCEPTED_EXECUTE || r->operation==LQ_ACCEPTED_RESOLVE){
        LiveCall call={.operation=r->operation==LQ_ACCEPTED_EXECUTE?1:2,
            .future=r->flags!=0,.commit=r->flags!=0,.budget=r->budget,
            .accepted=r->accepted,.revision=r->revision,.token=r->token};
        rc=live_dispatch(in,&call);out->receipt=call.result;
    }else if(r->operation==LQ_ACCEPTED_IDLE){
        Call call={.op=IDLE,.value=r->budget};rc=dispatch(in,&call);out->idle_result=call.idle;
    }else {
        IngressCall call={.operation=r->operation==LQ_ACCEPTED_RECOVER?0:r->operation==LQ_ACCEPTED_WRITE?1:2,
            .token=r->token,.cutoff=r->cutoff,.accepted=r->accepted,.revision=r->revision,
            .address=r->address,.size=r->length,.data=r->data};
        rc=ingress_dispatch(in,&call);out->receipt=call.result;
    }
    if(rc)return rc;
    out->struct_size=sizeof(*out);out->version=1;
    out->revision=r->operation==LQ_ACCEPTED_IDLE?r->revision:out->receipt.revision;
    /* No snapshot while the CPU/RAM are private. The receipt remains intact
     * so an owner can restore even when preparation failed after begin. */
    if(lq_test_live_pending(in) || out->receipt.prepare_status || out->receipt.run_status<0)return 0;
    out->state_status=lq_test_accepted_snapshot(in,r->operation!=LQ_ACCEPTED_IRQ && r->operation!=LQ_ACCEPTED_WRITE,out);
#if LQ_ACCEPTED_CORRUPT_PC
    if(out->valid)out->pc^=2;
#endif
#if LQ_ACCEPTED_STALE_REVISION
    if(out->valid)out->revision^=1;
#endif
    return 0;
}
static int accepted_invoke(LqCpu *cpu,const LqAcceptedRequest *request,uint32_t size,LqAcceptedResponse *out)
{
    if(!cpu || !cpu->ready || !request || !out || size!=sizeof(*out) ||
       request->struct_size!=sizeof(*request) || request->version!=1 ||
       request->operation<LQ_ACCEPTED_EXECUTE || request->operation>LQ_ACCEPTED_IDLE)return -EINVAL;
    const LqAcceptedRequest *r=request;
    if(r->operation==LQ_ACCEPTED_EXECUTE && (r->flags>1 || !r->budget || r->budget>64 || (!r->flags && r->budget!=1)))return -EINVAL;
    if(r->operation==LQ_ACCEPTED_RESOLVE && (!r->token || r->flags>1))return -EINVAL;
    if(r->operation==LQ_ACCEPTED_RECOVER && !r->token)return -EINVAL;
    if(r->operation==LQ_ACCEPTED_WRITE && (!r->data || !r->length || r->length>65536))return -EINVAL;
    if(r->operation==LQ_ACCEPTED_IRQ && r->length>1)return -EINVAL;
    if(cpu->accepted_sequence==UINT64_MAX)return -EOVERFLOW;
    AcceptedCall call={.request=*request};int rc=lq_tcg_arm_runtime_call(cpu->runtime,accepted_dispatch,&call);
    if(!rc){call.response.instance=(uint64_t)(uintptr_t)cpu;call.response.sequence=++cpu->accepted_sequence;*out=call.response;}return rc;
}
const LqAcceptedApi *lq_test_live_accepted_api(uint32_t version);
const LqAcceptedApi *lq_test_live_accepted_api(uint32_t version)
{
    static const LqAcceptedApi api={sizeof(api),1,accepted_invoke};return version==1?&api:NULL;
}
