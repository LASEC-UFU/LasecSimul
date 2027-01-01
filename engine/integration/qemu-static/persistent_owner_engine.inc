/* Included in the real exclusive engine, with its existing guards/dispatch.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "persistent_owner_api.h"
#include "qemu/main-loop.h"
typedef struct {
    LqCpu *cpu;
    LqTcgArmInstance *instance;
    LqPersistentOwnerCall callback;
    void *opaque;
    uint64_t limit,used,epoch;
    bool coalesce;
} PersistentOwnerScope;
static __thread PersistentOwnerScope *persistent_owner_scope;
/* No public mutator can enter while runtime.busy is held. The table exposes
 * only run/idle/IRQ/query. RUN invalidates before executing any guest/MMIO;
 * its successful post-sync establishes clean. IDLE invalidates conservatively
 * even though its own completion usually publishes time. IRQ/query do not
 * advance time or arm timers. This is not a cache across owner entries. */
static int persistent_sync(LqTcgArmInstance *instance)
{
    if(persistent_owner_scope && persistent_owner_scope->coalesce && persistent_clock_clean)return 0;
    int status=lq_tcg_arm_instance_native_sync(instance);
    persistent_clock_clean=persistent_owner_scope && !status;
    return status;
}
static int persistent_dispatch(Call *call)
{
    PersistentOwnerScope *scope=persistent_owner_scope;
    if(!scope)return -EPERM;
    /* MMIO callbacks have the BQL/running transaction: this capability is
     * deliberately only for the between-slice owner callback. */
    if(bql_locked())return -EBUSY;
#if !LQ_PERSISTENT_SKIP_EXIT
    if(qatomic_load_acquire(&scope->cpu->persistent_epoch)!=scope->epoch)return -EINTR;
#endif
    if(scope->used==scope->limit)return -E2BIG;
    ++scope->used;return dispatch(scope->instance,call);
}
static int persistent_run(uint64_t budget,LqCpuCheckedRun *out)
{
    if(!out)return -EINVAL;
    Call call={.op=RUN,.value=budget};int status=persistent_dispatch(&call);
    if(status>=0)*out=call.run;
    return status;
}
static int persistent_idle(uint64_t budget,LqCpuIdleResult *out)
{
    if(!out)return -EINVAL;
    Call call={.op=IDLE,.value=budget};int status=persistent_dispatch(&call);
    if(!status)*out=call.idle;
    return status;
}
static int persistent_irq(uint32_t line,uint32_t level)
{
    if(level>1)return -EINVAL;
    Call call={.op=IRQ,.reg=line,.on=level!=0};return persistent_dispatch(&call);
}
static int persistent_query_idle(LqCpuIdleState *out)
{
    if(!out)return -EINVAL;
    Call call={.op=IDLE_QUERY};int status=persistent_dispatch(&call);
    if(!status)*out=call.idle_state;
    return status;
}
static int persistent_enter_call(LqTcgArmInstance *instance,void *opaque)
{
    PersistentOwnerScope *scope=opaque;
    if(persistent_owner_scope || lq_test_live_bound(instance) || lq_tcg_arm_checkpoint_active(instance))return -EBUSY;
    int status=lq_tcg_arm_instance_native_sync(instance);if(status)return status;
    scope->instance=instance;persistent_owner_scope=scope;persistent_clock_clean=true;
    status=scope->callback(scope->opaque);
    persistent_owner_scope=NULL;persistent_clock_clean=false;
#if !LQ_PERSISTENT_SKIP_EXIT
    if(!status && qatomic_load_acquire(&scope->cpu->persistent_epoch)!=scope->epoch)status=-EINTR;
#endif
    return status;
}
static int persistent_enter(LqCpu *cpu,uint64_t limit,uint32_t flags,LqPersistentOwnerCall callback,void *opaque,uint64_t *used)
{
    if(!cpu || !callback || !used || !limit || limit>10000000 || flags>1)return -EINVAL;
    if(!cpu->ready || persistent_owner_scope)return -EBUSY;
    PersistentOwnerScope scope={.cpu=cpu,.callback=callback,.opaque=opaque,.limit=limit,
        .epoch=qatomic_load_acquire(&cpu->persistent_epoch),.coalesce=flags!=0};
    int status=lq_tcg_arm_runtime_call(cpu->runtime,persistent_enter_call,&scope);
    *used=scope.used;return status;
}
const LqPersistentOwnerApi *lq_test_persistent_owner_api(uint32_t);
const LqPersistentOwnerApi *lq_test_persistent_owner_api(uint32_t version)
{
    static const LqPersistentOwnerApi api={sizeof(api),1,persistent_enter,persistent_run,persistent_idle,persistent_irq,persistent_query_idle};
    return version==1?&api:NULL;
}
