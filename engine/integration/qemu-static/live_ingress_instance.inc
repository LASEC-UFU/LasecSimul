/* Appended after live_instance.inc in the CPU owner.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "live_ingress.h"
int lq_live_ingress_revision(CPUState *,uint64_t,uint64_t *);
int lq_live_ingress_write(CPUState *,uint32_t,const void *,uint32_t,uint64_t,uint64_t *);
int lq_test_ingress_plan(LqTcgArmInstance *,uint64_t,int64_t,uint64_t,uint64_t,uint64_t *);
int lq_test_ingress_input(LqTcgArmInstance *,bool,uint32_t,const void *,uint32_t,uint64_t,uint64_t,LqLiveReceipt *);
int lq_test_ingress_plan(LqTcgArmInstance *in,uint64_t token,int64_t cutoff,uint64_t accepted,uint64_t revision,uint64_t *units)
{
    int rc=operation_begin(in);if(rc)return rc;
    if(!arm_checkpoint || arm_checkpoint->instance!=in || arm_checkpoint->token!=token)rc=-EINVAL;
    if(!rc)rc=lq_live_memory_ready(in->cpu,revision);
    if(!rc && (cutoff< -1 || accepted>INT64_MAX || (cutoff>=0 && (uint64_t)cutoff>=accepted)))rc=-EINVAL;
    if(!rc){const ArmCheckpoint *s=arm_checkpoint;const LqClock *origin=&s->plan.saved_clock.own;LqTime edge;
        if(!lq_clock_edge(origin,0,&edge) || accepted<(uint64_t)edge)rc=-EAGAIN;
        else *units=MIN(lq_clock_budget(origin,cutoff),in->io.cycles-s->plan.cpu.cycles);
    }
    bql_unlock();return rc;
}
int lq_test_ingress_input(LqTcgArmInstance *in,bool write,uint32_t address,const void *data,uint32_t size,uint64_t accepted,uint64_t revision,LqLiveReceipt *out)
{
    int rc=operation_begin(in);if(rc)return rc;
    if(arm_checkpoint)rc=-EBUSY;
    if(!rc)rc=lq_live_memory_ready(in->cpu,revision);
    LqLiveReceipt before={0};
    if(!rc)rc=live_receipt(in,&before);
    if(!rc && (accepted>INT64_MAX || accepted<(uint64_t)before.own.now_ps+(before.own.phase!=0)))rc=-EAGAIN;
    uint64_t next=revision;
    if(!rc && write)rc=lq_live_ingress_write(in->cpu,address,data,size,revision,&next);
    if(!rc && !write){
        if(revision==UINT64_MAX)rc=-EOVERFLOW;
        else {rc=lq_tcg_arm_set_irq(in->cpu,address,size!=0)?0:-EINVAL;if(!rc){rc=lq_live_ingress_revision(in->cpu,revision,&next);g_assert(!rc);}}
    }
    if(!rc){rc=live_receipt(in,out);g_assert(!rc);out->revision=next;out->stage=LQ_LIVE_STEP;}
    bql_unlock();return rc;
}
