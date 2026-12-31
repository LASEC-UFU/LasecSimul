/* Combined owner dispatch: begin/run/receipt, then commit without replay.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "live_block.h"
int lq_test_live_bind(LqTcgArmInstance *,const LqLiveBinding *,uint32_t,uint64_t);
int lq_test_live_begin(LqTcgArmInstance *,bool,uint64_t,uint64_t,uint64_t,LqLiveReceipt *,uint64_t *);
int lq_test_live_sample(LqTcgArmInstance *,bool,LqLiveReceipt *);
int lq_test_live_resolve(LqTcgArmInstance *,uint64_t,bool,uint64_t,uint64_t,LqLiveReceipt *);
typedef struct LiveCall {
    const LqLiveBinding *bindings;uint32_t count;uint64_t budget,accepted,revision,token;
    unsigned operation;bool future,commit;LqLiveReceipt result;
} LiveCall;
static int live_dispatch(LqTcgArmInstance *in,void *opaque)
{
    LiveCall *c=opaque;int status;
    g_assert(!live_api_entry);live_api_entry=true;
    if(c->operation==0)status=lq_test_live_bind(in,c->bindings,c->count,c->revision);
    else if(c->operation==2)status=lq_test_live_resolve(in,c->token,c->commit,c->accepted,c->revision,&c->result);
    else {
        uint64_t allowed=0;status=lq_test_live_begin(in,c->future,c->budget,c->accepted,c->revision,&c->result,&allowed);
        if(!status){
            uint64_t completed=0,instructions=0;int run_status=0;bool sampled=false;
            for(unsigned retry=0;completed<allowed && retry<64;++retry){
                sampled=false;Call run={.op=RUN,.value=allowed-completed};run_status=dispatch(in,&run);
                if(run_status<0)break;
                c->result.run=run.run;completed+=run.run.result.cycles;instructions+=run.run.result.instructions;
                status=lq_test_live_sample(in,c->future,&c->result);sampled=true;
                if(status || c->result.blocked || run_status || !run.run.has_stop || run.run.time_status ||
                   (run.run.result.stop!=LQ_STOP_EXIT && run.run.result.stop!=LQ_STOP_BUDGET))break;
                if(!c->future)break; // accepted zero-unit exits retain their Core FIFO turn
            }
            if(!sampled){int checked=lq_test_live_sample(in,c->future,&c->result);g_assert(!checked);}
            c->result.run.result.cycles=completed;c->result.run.result.instructions=instructions;c->result.run_status=run_status;
            // A live token remains observable even if execution/preparation
            // failed. The caller can still restore it instead of leaking it.
            if(status)c->result.prepare_status=status;
            status=0;
        }
    }
    live_api_entry=false;return status;
}
static int live_bind(LqCpu *cpu,const LqLiveBinding *bindings,uint32_t count,uint64_t revision)
{
    if(!cpu || !cpu->ready || !bindings || !count)return -EINVAL;
    LiveCall c={.bindings=bindings,.count=count,.revision=revision};return lq_tcg_arm_runtime_call(cpu->runtime,live_dispatch,&c);
}
static int live_execute(LqCpu *cpu,uint32_t future,uint64_t budget,uint64_t accepted,uint64_t revision,uint32_t size,LqLiveReceipt *out)
{
    if(!cpu || !cpu->ready || !out || size!=sizeof(*out) || future>1 || !budget || budget>64 || (!future && budget!=1))return -EINVAL;
    LiveCall c={.operation=1,.future=future,.budget=budget,.accepted=accepted,.revision=revision};
    int status=lq_tcg_arm_runtime_call(cpu->runtime,live_dispatch,&c);if(!status)*out=c.result;return status;
}
static int live_resolve(LqCpu *cpu,uint64_t token,uint32_t commit,uint64_t accepted,uint64_t revision,uint32_t size,LqLiveReceipt *out)
{
    if(!cpu || !cpu->ready || !out || size!=sizeof(*out) || !token || commit>1)return -EINVAL;
    LiveCall c={.operation=2,.token=token,.commit=commit,.accepted=accepted,.revision=revision};
    int status=lq_tcg_arm_runtime_call(cpu->runtime,live_dispatch,&c);if(!status)*out=c.result;return status;
}
const LqLiveApi *lq_test_live_block_api(uint32_t version);
const LqLiveApi *lq_test_live_block_api(uint32_t version)
{
    static const LqLiveApi api={sizeof(LqLiveApi),1,live_bind,live_execute,live_resolve};return version==1?&api:NULL;
}
