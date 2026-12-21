/* Bound archive/DWT bridge on the live private CPU. Aggregate v3 application
 * is deliberately refused until its own transaction exists.
 * SPDX-License-Identifier: GPL-3.0-or-later */
typedef struct BoundClock { LqEvents *queue;int64_t origin; } BoundClock;
static int64_t bound_now(void *opaque) { BoundClock *c=opaque;return (c->queue->now-c->origin)/1000; }
static int bound_deadline(void *opaque,int64_t ns,LqTime *edge)
{
    BoundClock *c=opaque;if(ns<0 || ns>(INT64_MAX-c->origin)/1000) return -ERANGE;
    *edge=ns*1000+c->origin;return 0;
}
static void bound_failed(void *opaque,int status) { CHECK(false); }
static uint32_t bound_dwt(CPUState *cpu)
{
    uint8_t value[4];CHECK(address_space_read(cpu_get_address_space(cpu,0),0xe0001004,
                                            MEMTXATTRS_UNSPECIFIED,value,4)==MEMTX_OK);
    return ldl_le_p(value);
}
static void probe_bound_snapshot(CPUState *cpu)
{
    ARMv7MState *system=ARMV7M(OBJECT(ARM_CPU(cpu)->env.nvic)->parent);
    ptimer_state *timer=system->systick[M_REG_NS].ptimer;
    LqTcgPtimerCore route;LqEvents q;LqEvent *heap[1]={0};
    CHECK(lq_events_init(&q,heap,1,375000));lq_tcg_ptimer_core_init(&route);
    BoundClock first={&q,0},second={&q,125000};
    LqTcgPtimerHost host={&q,&first,bound_now,bound_deadline,bound_failed,0};
    write32(cpu,0xe000e014,15);write32(cpu,0xe000e010,7);
    ptimer_transaction_begin(timer);ptimer_set_count(timer,16);ptimer_transaction_commit(timer);
    CHECK(lq_tcg_ptimer_core_bind(&route,timer,&host)==0);
    CHECK(bound_dwt(cpu)==123 && route.event.at==1375000);
    size_t size;uint8_t *blob=capture_cpu_archive(&size);
    CHECK(ldl_be_p(blob+8)==3);LqTcgArmSnapshotView view;
    CHECK(lq_tcg_arm_snapshot_envelope(&runner,blob,size,&view)==0 && view.core_timer);
    CHECK(view.sections[3].version==1 && view.sections[3].size==125);
    LqTcgArmSnapshotState plan;
    CHECK(lq_tcg_arm_snapshot_state(&runner,blob,size,&plan)==0);
    CHECK(plan.controllers.core_timer && plan.controllers.bound_timer.core_now_ps==375000 &&
          plan.controllers.bound_timer.native_now_ns==375 && plan.temporal.pending.edge_ps==1375000 &&
          plan.controllers.dwt_count==123 && plan.controllers.dwt_since==375);
    archive_unchanged(blob,size);
    LqTcgArmSnapshotState sentinel;memset(&sentinel,0xa5,sizeof(sentinel));
    uint8_t *bad=g_memdup2(blob,size);size_t wire=view.sections[3].data-blob+12;
    for(unsigned n=0;n<LQ_TCG_PTIMER_WIRE_SIZE;++n) {
        LqTcgPtimerSnapshot untouched;memset(&untouched,0xa5,sizeof(untouched));
        LqTcgPtimerSnapshot out=untouched;
        CHECK(lq_tcg_ptimer_decode(blob+wire,n,&out)==-EINVAL && !memcmp(&out,&untouched,sizeof(out)));
    }
    bad[wire+108]=1;plan=sentinel;
    CHECK(lq_tcg_arm_snapshot_state(&runner,bad,size,&plan)==-EBADMSG);
    CHECK(!memcmp(&plan,&sentinel,sizeof(plan)));memcpy(bad,blob,size);
    stq_be_p(bad+wire+84,ldq_be_p(bad+wire+84)+1);plan=sentinel;
    CHECK(lq_tcg_arm_snapshot_state(&runner,bad,size,&plan)==-EBADMSG);
    CHECK(!memcmp(&plan,&sentinel,sizeof(plan)));memcpy(bad,blob,size);
    stq_be_p(bad+wire+92,1375001);plan=sentinel;
    CHECK(lq_tcg_arm_snapshot_state(&runner,bad,size,&plan)==-EBADMSG);
    CHECK(!memcmp(&plan,&sentinel,sizeof(plan)));
    CHECK(lq_tcg_arm_snapshot_state(&runner,blob,size,&plan)==0);
    LqTcgClockSample future=view.clock;
    if(future.mode==LQ_TCG_CLOCK_RATIONAL) {
        CHECK(lq_clock_advance(&future.global,1));CHECK(lq_clock_advance(&future.own,1));
    } else { future.legacy_global_ns+=62.5;future.legacy_own_ns+=62.5; }
    future.reported_global_ns=437;
    LqTcgControllerSnapshot controllers=plan.controllers;controllers.shift_ns=62;
    LqTcgSnapshotTemporal temporal;
    CHECK(lq_tcg_arm_snapshot_temporal(&view.clock,&future,&controllers,&temporal)==0);
    CHECK(!temporal.exact_ns_origin && temporal.pending.edge_ps==1437500);
    CHECK(lq_tcg_arm_restore(&runner,blob,size)==-ENOTSUP);archive_unchanged(blob,size);
    /* Controlled queue advance tests DWT's clock source, without running CPU
     * or claiming the Core queue has been synchronized to its live frontier. */
    size_t fired;CHECK(lq_events_run(&q,500000,1,&fired)==LQ_EVENT_OK && !fired);
    CHECK(bound_dwt(cpu)==125);
    host.opaque=&second;
    CHECK(lq_tcg_ptimer_core_restore(&route,&plan.controllers.bound_timer,&host,true)==0);
    CHECK(route.event.at==1500000 && bound_dwt(cpu)==123);
    size_t needed=123;CHECK(lq_tcg_arm_save(&runner,NULL,0,&needed)==-EXDEV && needed==123);
    CHECK(lq_tcg_ptimer_core_unbind(&route)==0 && !q.count && !q.reserved);
    CHECK(lq_tcg_arm_restore(&runner,blob,size)==-ENOTSUP);
    CHECK(bound_dwt(cpu)==123 && !native_load_calls);
    write32(cpu,0xe000e010,4);g_free(blob);g_free(bad);
    puts("ARM core bound snapshot: version=3 expiryPs=1375000 fractionalPlanPs=1437500 dwt=123,125,123 aggregate=refused nativeLoads=0");
}
