/* Single-owner cancellation/materialization before admitting an input.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "live_ingress.h"
int lq_test_ingress_plan(LqTcgArmInstance *,uint64_t,int64_t,uint64_t,uint64_t,uint64_t *);
int lq_test_ingress_input(LqTcgArmInstance *,bool,uint32_t,const void *,uint32_t,uint64_t,uint64_t,LqLiveReceipt *);
typedef struct IngressCall {uint64_t token,accepted,revision;int64_t cutoff;uint32_t operation,address,size;const void *data;LqLiveReceipt result;} IngressCall;
static int ingress_dispatch(LqTcgArmInstance *in,void *opaque)
{
    IngressCall *c=opaque;
    if(c->operation!=0)return lq_test_ingress_input(in,c->operation==1,c->address,c->data,c->size,c->accepted,c->revision,&c->result);
    uint64_t units=0;int rc=lq_test_ingress_plan(in,c->token,c->cutoff,c->accepted,c->revision,&units);if(rc)return rc;
    rc=lq_test_live_resolve(in,c->token,false,0,c->revision,&c->result);if(rc)return rc;
    // After rollback the old token has been consumed. All subsequent failures
    // return an explicit receipt; the caller must not admit the input yet.
    if(!units)return 0;
#ifdef LQ_LIVE_INGRESS_SKIP_REPLAY
    return 0;
#endif
    LiveCall replay={.operation=1,.future=true,.budget=units,.accepted=c->accepted,.revision=c->revision};
    rc=live_dispatch(in,&replay);c->result=replay.result;
    if(rc){c->result.prepare_status=rc;return 0;}
    if(c->result.run_status<0 || c->result.prepare_status || !c->result.run.has_stop || c->result.run.time_status ||
       c->result.run.result.cycles!=units || c->result.blocked){c->result.prepare_status=-EPROTO;return 0;}
    LqLiveReceipt committed={0};rc=lq_test_live_resolve(in,c->result.token,true,c->accepted,c->revision,&committed);
    if(rc)c->result.prepare_status=rc;
    else {committed.run=c->result.run;c->result=committed;}
    return 0;
}
static int ingress_recover(LqCpu *cpu,uint64_t token,int64_t cutoff,uint64_t accepted,uint64_t revision,uint32_t size,LqLiveReceipt *out)
{
    if(!cpu || !cpu->ready || !token || !out || size!=sizeof(*out))return -EINVAL;
    IngressCall call={.token=token,.cutoff=cutoff,.accepted=accepted,.revision=revision};
    int rc=lq_tcg_arm_runtime_call(cpu->runtime,ingress_dispatch,&call);if(!rc)*out=call.result;return rc;
}
static int ingress_write(LqCpu *cpu,uint32_t address,const void *data,uint32_t length,uint64_t accepted,uint64_t revision,uint32_t size,LqLiveReceipt *out)
{
    if(!cpu || !cpu->ready || !data || !length || length>65536 || !out || size!=sizeof(*out))return -EINVAL;
    IngressCall call={.operation=1,.address=address,.data=data,.size=length,.accepted=accepted,.revision=revision};
    int rc=lq_tcg_arm_runtime_call(cpu->runtime,ingress_dispatch,&call);if(!rc)*out=call.result;return rc;
}
static int ingress_irq(LqCpu *cpu,uint32_t line,uint32_t level,uint64_t accepted,uint64_t revision,uint32_t size,LqLiveReceipt *out)
{
    if(!cpu || !cpu->ready || level>1 || !out || size!=sizeof(*out))return -EINVAL;
    IngressCall call={.operation=2,.address=line,.size=level,.accepted=accepted,.revision=revision};
    int rc=lq_tcg_arm_runtime_call(cpu->runtime,ingress_dispatch,&call);if(!rc)*out=call.result;return rc;
}
const LqLiveIngressApi *lq_test_live_ingress_api(uint32_t version);
const LqLiveIngressApi *lq_test_live_ingress_api(uint32_t version)
{
    static const LqLiveIngressApi api={sizeof(api),1,ingress_recover,ingress_write,ingress_irq};return version==1?&api:NULL;
}
