/* Real guest replay and real bound SysTick expiry after a fractional restore.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static LqTcgPtimerCore core_route;
static LqEvents core_queue;
static LqEvent *core_heap[1];
typedef struct CoreDomain { int64_t origin,phase;bool fault; } CoreDomain;
static CoreDomain core_domains[3];
static uint8_t *core_state;
static size_t core_state_size;
static bool core_loaded,core_committing;
static unsigned core_notifies,core_refusals;
static int64_t core_now(void *opaque) { CoreDomain *d=opaque;return (core_queue.now-d->origin)/1000; }
static int core_edge(void *opaque,int64_t ns,LqTime *edge)
{
    CoreDomain *d=opaque;
    if(d->fault || ns<0 || ns>(INT64_MAX-d->origin-1)/1000) return -ERANGE;
    *edge=ns*1000+d->origin+d->phase;return 0;
}
static void core_failed(void *opaque,int status) { CHECK(false); }
static void core_changed(void *opaque)
{
    ++core_notifies;
    if(!core_committing) return;
    CPUState *cpu=io.cpu;ARMv7MState *s=ARMV7M(OBJECT(ARM_CPU(cpu)->env.nvic)->parent);
    CHECK(io.cycles==6 && ARM_CPU(cpu)->env.regs[0]==42 && ARM_CPU(cpu)->env.regs[15]==268);
    CHECK(cpu->halted && s->nvic.prigroup[M_REG_NS]==3 && s->systick[M_REG_NS].control==7);
    CHECK(s->dwt.count==123 && s->dwt.since_ns==375 && s->dwt.ctrl==0x40000001);
    CHECK(core_route.event.at==core_queue.now+1000000 && !native_load_calls);
}
static LqTcgPtimerHost core_host(unsigned index)
{
    return (LqTcgPtimerHost){&core_queue,&core_domains[index],core_now,core_edge,core_failed,0,core_changed};
}
static LqClock core_own(CPUState *cpu)
{
    LqTcgClockSample sample;CHECK(lq_tcg_clock_capture(cpu,&sample)==0);
    if(sample.mode==LQ_TCG_CLOCK_RATIONAL) return sample.own;
    LqClock own;CHECK(lq_clock_init_ratio(&own,(int64_t)(sample.legacy_own_ns*1000),62500,1));return own;
}
static void sync_core_queue(CPUState *cpu)
{
    if(!core_route.timer) return;
    CHECK(lq_tcg_clock_publish_completed_single(cpu)==0);
    LqTcgClockSample sample;CHECK(lq_tcg_clock_capture(cpu,&sample)==0);
    LqTcgClockDeadline at;CHECK(lq_tcg_clock_deadline(&sample,&sample,sample.reported_global_ns,&at)==0);
    size_t fired;CHECK(lq_events_run(&core_queue,at.edge_ps,8,&fired)==LQ_EVENT_OK);
}
static uint64_t core_budget(CPUState *cpu,uint64_t limit)
{
    if(!core_route.timer || lq_events_next(&core_queue)==LQ_TIME_NEVER) return limit;
    LqClock own=core_own(cpu);uint64_t cycles=lq_clock_cycles_to(&own,lq_events_next(&core_queue));
    CHECK(cycles>0);return MIN(cycles,limit);
}
static void core_archive_equal(const uint8_t *expected,size_t size)
{
    size_t used;uint8_t *actual=capture_cpu_archive(&used);CHECK(used==size);
    LqTcgArmSnapshotView view;CHECK(lq_tcg_arm_snapshot_envelope(&runner,expected,size,&view)==0);
    uint8_t *canonical=g_memdup2(expected,size);
    size_t sequence=view.sections[3].data-expected+12+100;
    /* Ticket is deliberately fresh, diagnostic and not logical timer state. */
    memcpy(canonical+sequence,actual+sequence,8);
    CHECK(!memcmp(canonical,actual,size));g_free(canonical);g_free(actual);
}
static void reject_core(const void *blob,size_t size,const LqTcgPtimerHost *host,int expected)
{
    size_t before_size;uint8_t *before=capture_cpu_archive(&before_size);
    LqTcgPtimerCore route=core_route;LqEvents queue=core_queue;LqEvent *heap=core_heap[0];
    unsigned notifications=core_notifies;
    CHECK(lq_tcg_arm_restore_core(&runner,blob,size,&core_route,host)==expected);
    archive_unchanged(before,before_size);
    CHECK(!memcmp(&route,&core_route,sizeof(route)) && !memcmp(&queue,&core_queue,sizeof(queue)) && heap==core_heap[0]);
    CHECK(notifications==core_notifies);g_free(before);++core_refusals;
}
static void apply_core(const LqTcgPtimerHost *host)
{
    unsigned notifications=core_notifies;uint64_t raw=icount_get_raw();
    int64_t global=qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL),queue=core_queue.now;
    core_committing=true;
    CHECK(lq_tcg_arm_restore_core(&runner,core_state,core_state_size,&core_route,host)==0);
    core_committing=false;
    CHECK(core_notifies==notifications+1 && core_queue.now==queue && qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL)==global);
    CHECK((uint64_t)icount_get_raw()==raw && !native_load_calls);
}
static void prepare_core_restore(CPUState *cpu)
{
    CHECK(lq_tcg_clock_hold_native_warp(cpu,true)==0);
    CHECK(lq_tcg_clock_publish_completed_single(cpu)==0);
    ARMv7MState *s=ARMV7M(OBJECT(ARM_CPU(cpu)->env.nvic)->parent);
    write32(cpu,0xe000e100,1);write32(cpu,0xe000e400,0x20);s->nvic.prigroup[M_REG_NS]=3;
    write32(cpu,0xe000edfc,(1u<<24)|(1u<<16));write32(cpu,0xe0001000,1);write32(cpu,0xe0001004,123);
    write32(cpu,0xe000e014,15);write32(cpu,0xe000e010,7);
    ptimer_transaction_begin(s->systick[M_REG_NS].ptimer);ptimer_set_count(s->systick[M_REG_NS].ptimer,16);
    ptimer_transaction_commit(s->systick[M_REG_NS].ptimer);
    size_t native_size;uint8_t *native=capture_cpu_archive(&native_size);
    CHECK(lq_events_init(&core_queue,core_heap,1,375000));lq_tcg_ptimer_core_init(&core_route);
    LqTcgPtimerHost host=core_host(0);
    CHECK(lq_tcg_ptimer_core_bind(&core_route,s->systick[M_REG_NS].ptimer,&host)==0);
    core_state=capture_cpu_archive(&core_state_size);
    CHECK(core_route.event.at==1375000);
    reject_core(native,native_size,&host,-ENOTSUP);g_free(native);
    uint8_t *bad=g_memdup2(core_state,core_state_size);bad[0]^=1;
    reject_core(bad,core_state_size,&host,-EBADMSG);memcpy(bad,core_state,core_state_size);
    LqTcgArmSnapshotView view;CHECK(lq_tcg_arm_snapshot_envelope(&runner,core_state,core_state_size,&view)==0);
    stl_be_p(bad+(view.sections[0].data-core_state)+4,CPU_INTERRUPT_RESET);
    reject_core(bad,core_state_size,&host,-ENOTSUP);
    LqTcgPtimerHost invalid=core_host(1);
    core_domains[1].phase=1;reject_core(core_state,core_state_size,&invalid,-EXDEV);core_domains[1].phase=0;
    core_domains[1].fault=true;reject_core(core_state,core_state_size,&invalid,-ERANGE);core_domains[1].fault=false;
    size_t unchanged_size;uint8_t *unchanged=capture_cpu_archive(&unchanged_size);
    core_queue.now+=1;core_domains[1].origin=1;
    CHECK(lq_tcg_arm_restore_core(&runner,core_state,core_state_size,&core_route,&invalid)==-EXDEV);
    core_queue.now-=1;core_domains[1].origin=0;archive_unchanged(unchanged,unchanged_size);g_free(unchanged);++core_refusals;
    core_queue.sequence=UINT64_MAX;reject_core(core_state,core_state_size,&host,-EOVERFLOW);core_queue.sequence=1;
    CHECK(lq_tcg_arm_set_irq(cpu,0,true));reject_core(core_state,core_state_size,&host,-EXDEV);
    CHECK(lq_tcg_arm_set_irq(cpu,0,false));
    bql_unlock();CHECK(lq_tcg_arm_restore_core(&runner,core_state,core_state_size,&core_route,&host)==-EINVAL);bql_lock();++core_refusals;
    async_run_on_cpu(cpu,restore_queued,RUN_ON_CPU_NULL);
    reject_core(core_state,core_state_size,&host,-EBUSY);process_queued_cpu_work(cpu);
    /* Mutate every aggregate leg, then compare the full v3 bytes except ticket. */
    ARM_CPU(cpu)->env.regs[0]=99;io.cycles=77;s->nvic.prigroup[M_REG_NS]=0;
    s->nvic.vectors[16].prio=0x70;s->dwt.count=9;s->dwt.since_ns=0;s->dwt.ctrl^=1;
    ptimer_transaction_begin(s->systick[M_REG_NS].ptimer);ptimer_set_limit(s->systick[M_REG_NS].ptimer,31,1);
    ptimer_stop(s->systick[M_REG_NS].ptimer);ptimer_transaction_commit(s->systick[M_REG_NS].ptimer);
    s->systick[M_REG_NS].control=4;
    apply_core(&host);core_archive_equal(core_state,core_state_size);
    g_free(bad);
    puts("ARM core bound restore: sameEpoch=1 allLegs=1 notification=afterCommit nativeLoads=0");
}
static void advance_core_restore(CPUState *cpu)
{
    if(core_loaded) return;
    CHECK(delivered==1 && core_queue.now==437500);
    core_domains[1].origin=62500;LqTcgPtimerHost host=core_host(1);
    ram_data[0x100]=0xa6;apply_core(&host);
    CHECK(core_route.event.at==1437500 && core_now(&core_domains[1])==375 && ram_data[0x100]==0xa6);
    core_loaded=true;state_shift_ps=62500;delivered=0;
    CHECK(lq_tcg_arm_set_irq(cpu,0,true));CHECK(lq_tcg_arm_set_irq(cpu,0,false));
    puts("ARM core bound restore: shiftPs=62500 expiryPs=1437500 replayInstructions=1 ram=preserved raw=preserved");
}
static void finish_core_restore(CPUState *cpu)
{
    CHECK(core_loaded && core_refusals==10 && core_queue.now==1000000);
    LqClock expected=core_own(cpu),after=expected;CHECK(lq_clock_advance(&after,1));
    CHECK(lq_tcg_clock_idle(cpu,&expected,&after,1062500,true)==0);sync_core_queue(cpu);
    core_domains[2].origin=687500;LqTcgPtimerHost host=core_host(2);apply_core(&host);
    CHECK(core_route.event.at==2062500);
    expected=core_own(cpu);after=expected;CHECK(lq_clock_advance(&after,16));uint64_t raw=icount_get_raw();
    CHECK(lq_tcg_clock_idle(cpu,&expected,&after,2062500,true)==0);sync_core_queue(cpu);
    CHECK((uint64_t)icount_get_raw()==raw && core_queue.now==2062500 && core_route.event.at==3062500);
    ARMv7MState *s=ARMV7M(OBJECT(ARM_CPU(cpu)->env.nvic)->parent);
    CHECK(s->nvic.vectors[ARMV7M_EXCP_SYSTICK].pending && (s->systick[M_REG_NS].control&(1u<<16)));
    CHECK(s->nvic.vectpending==ARMV7M_EXCP_SYSTICK && (cpu->interrupt_request&CPU_INTERRUPT_HARD));
    uint8_t value[4];CHECK(address_space_read(cpu_get_address_space(cpu,0),0xe0001004,MEMTXATTRS_UNSPECIFIED,value,4)==MEMTX_OK);
    CHECK(ldl_le_p(value)==139);
    CHECK(lq_tcg_clock_hold_native_warp(cpu,false)==0 && !lq_tcg_clock_warp_held());
    g_free(core_state);core_state=NULL;
    puts("ARM core bound restore suite: rejected=10 sameEpoch=1 fractionalReplay=1 afterReset=1 timerFiredPs=2062500 dwt=139 nativeLoads=0");
}
