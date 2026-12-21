/* Native-controller transaction and live IRQ replay on the private core.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static uint8_t *saved_state;
static size_t saved_state_size;
static bool state_loaded;
static unsigned state_refusals;
static int64_t route_now(void *opaque) { return qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL); }
static int route_deadline(void *opaque,int64_t ns,LqTime *edge)
{
    if(ns<0 || ns>INT64_MAX/1000) return -ERANGE;
    *edge=ns*1000;return 0;
}
static void route_failed(void *opaque,int status) { CHECK(false); }
static void reject_restore_state(const void *blob,size_t size,int expected)
{
    size_t before_size;uint8_t *before=capture_cpu_archive(&before_size);
    CHECK(lq_tcg_arm_restore(&runner,blob,size)==expected);
    archive_unchanged(before,before_size);g_free(before);++state_refusals;
}
static void prepare_state_restore(CPUState *cpu)
{
    CHECK(lq_tcg_clock_hold_native_warp(cpu,true)==0);
    CHECK(lq_tcg_clock_publish_completed_single(cpu)==0);
    ARMv7MState *system=ARMV7M(OBJECT(ARM_CPU(cpu)->env.nvic)->parent);
    write32(cpu,0xe000e100,1);
    write32(cpu,0xe000e400,0x20);
    system->nvic.prigroup[M_REG_NS]=3;
    write32(cpu,0xe000edfc,(1u<<24)|(1u<<16));write32(cpu,0xe0001000,1);
    write32(cpu,0xe0001004,123);
    write32(cpu,0xe000e010,4); /* canonical disabled CPU-clock SysTick */
    size_t disabled_size;uint8_t *disabled=capture_cpu_archive(&disabled_size);
    LqTcgPtimerCore route;LqEvents queue;LqEvent *storage[1];
    CHECK(lq_events_init(&queue,storage,1,qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL)*1000));
    lq_tcg_ptimer_core_init(&route);
    LqTcgPtimerHost host={&queue,NULL,route_now,route_deadline,route_failed,0};
    CHECK(lq_tcg_ptimer_core_bind(&route,system->systick[M_REG_NS].ptimer,&host)==0);
    uint32_t reg=ARM_CPU(cpu)->env.regs[0];uint64_t cycles=io.cycles,raw=icount_get_raw();
    CHECK(lq_tcg_arm_restore(&runner,disabled,disabled_size)==-EBUSY);
    CHECK(route.timer && queue.reserved==1 && !queue.count);
    CHECK(ARM_CPU(cpu)->env.regs[0]==reg && io.cycles==cycles && (uint64_t)icount_get_raw()==raw);
    CHECK(lq_tcg_ptimer_core_unbind(&route)==0);archive_unchanged(disabled,disabled_size);g_free(disabled);
    ++state_refusals;
    if(snapshot_bound) probe_bound_snapshot(cpu);
    write32(cpu,0xe000e014,15);write32(cpu,0xe000e010,7);
    /* Prime a native 16-cycle in-flight interval. Current count can exceed a
     * newly reduced reload; this is a component setup, not a CVR MMIO write. */
    ptimer_transaction_begin(system->systick[M_REG_NS].ptimer);
    ptimer_set_count(system->systick[M_REG_NS].ptimer,16);
    ptimer_transaction_commit(system->systick[M_REG_NS].ptimer);
    saved_state=capture_cpu_archive(&saved_state_size);
    LqTcgArmSnapshotView view;LqTcgArmSnapshotState plan;
    CHECK(lq_tcg_arm_snapshot_envelope(&runner,saved_state,saved_state_size,&view)==0);
    CHECK(lq_tcg_arm_snapshot_state(&runner,saved_state,saved_state_size,&plan)==0);
    fprintf(stderr,"ARM core state timer: now=%" PRId64 " last=%" PRId64 " next=%" PRId64 " delta=%" PRIu64 " expiry=%" PRId64 " period=%" PRId64 "+%u/2^32 enabled=%u\n",qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL),plan.controllers.timer_last,plan.controllers.timer_next,plan.controllers.timer_delta,plan.controllers.timer_expiry,plan.controllers.timer_period,plan.controllers.timer_period_frac,plan.controllers.timer_enabled);
    CHECK(plan.controllers.timer_enabled==1 && plan.controllers.timer_expiry==1375);
    CHECK(plan.controllers.dwt_count==123 && plan.controllers.dwt_since==375);
    uint8_t *bad=g_memdup2(saved_state,saved_state_size);
    size_t common=view.sections[0].data-saved_state,nvic=view.sections[2].data-saved_state;
    size_t systick=view.sections[3].data-saved_state,dwt=view.sections[4].data-saved_state;
    bad[0]^=1;reject_restore_state(bad,saved_state_size,-EBADMSG);memcpy(bad,saved_state,saved_state_size);
    stl_be_p(bad+common+4,plan.cpu.interrupt_request|CPU_INTERRUPT_RESET);
    reject_restore_state(bad,saved_state_size,-ENOTSUP);memcpy(bad,saved_state,saved_state_size);
    bad[nvic+1]^=1;reject_restore_state(bad,saved_state_size,-EBADMSG);memcpy(bad,saved_state,saved_state_size);
    CHECK(view.sections[3].size==82);
    stq_be_p(bad+systick+57,plan.controllers.timer_last+1);
    reject_restore_state(bad,saved_state_size,-EBADMSG);memcpy(bad,saved_state,saved_state_size);
    bad[dwt+8]^=0x80;reject_restore_state(bad,saved_state_size,-EBADMSG);
    CHECK(lq_tcg_arm_set_irq(cpu,0,true));
    reject_restore_state(saved_state,saved_state_size,-EXDEV);
    CHECK(lq_tcg_arm_set_irq(cpu,0,false));
    CHECK(lq_tcg_arm_restore(&runner,saved_state,saved_state_size)==0);
    archive_unchanged(saved_state,saved_state_size);
    ARM_CPU(cpu)->env.regs[0]^=0x100;io.cycles+=77;
    system->nvic.prigroup[M_REG_NS]^=1;system->nvic.vectors[16].prio^=0x10;
    system->nvic.vectors[16].pending=1;system->nvic.vectors[16].active=1;
    system->dwt.count^=0x55;system->dwt.since_ns=0;system->dwt.ctrl^=1;system->dwt.demcr^=1u<<16;
    ptimer_transaction_begin(system->systick[M_REG_NS].ptimer);
    ptimer_set_limit(system->systick[M_REG_NS].ptimer,31,1);
    ptimer_stop(system->systick[M_REG_NS].ptimer);ptimer_transaction_commit(system->systick[M_REG_NS].ptimer);
    system->systick[M_REG_NS].control=4;
    CHECK(lq_tcg_arm_restore(&runner,saved_state,saved_state_size)==0);
    archive_unchanged(saved_state,saved_state_size);
    CHECK(!native_load_calls);g_free(bad);
    puts("ARM core state restore: sameEpoch=1 boundTimer=refused externalLevel=refused nativeLoads=0");
}
static void advance_state_restore(CPUState *cpu)
{
    if(state_loaded || !delivered) return;
    CHECK(lq_tcg_clock_publish_completed_single(cpu)==0);
    if(delivered==1) {
        reject_restore_state(saved_state,saved_state_size,-ENOTSUP);
        puts("ARM core state restore: fractionalOrigin=refused");return;
    }
    CHECK(delivered==2);
    uint64_t raw=icount_get_raw();int64_t now=qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    CHECK(now==500);ram_data[0x100]=0xa6;
    CHECK(lq_tcg_arm_restore(&runner,saved_state,saved_state_size)==0);
    CHECK((uint64_t)icount_get_raw()==raw && qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL)==now);
    CHECK(ram_data[0x100]==0xa6 && io.cycles==6 && ARM_CPU(cpu)->env.regs[15]==268 && cpu->halted);
    LqTcgArmSnapshotState plan;
    CHECK(lq_tcg_arm_snapshot_state(&runner,saved_state,saved_state_size,&plan)==0);
    CHECK(plan.controllers.shift_ns==125 && plan.controllers.timer_expiry==1500 && plan.controllers.dwt_since==500);
    size_t size;uint8_t *after=capture_cpu_archive(&size);LqTcgArmSnapshotState loaded;
    CHECK(lq_tcg_arm_snapshot_state(&runner,after,size,&loaded)==0);
    CHECK(loaded.controllers.timer_expiry==1500 && loaded.controllers.timer_last==500 && loaded.controllers.dwt_since==500);
    g_free(after);
    state_shift_ps=125000;state_loaded=true;delivered=0;
    CHECK(lq_tcg_arm_set_irq(cpu,0,true));CHECK(lq_tcg_arm_set_irq(cpu,0,false));
    puts("ARM core state restore: epochShiftNs=125 timerExpiryNs=1500 dwtSinceNs=500 cycles=6 raw=preserved ram=preserved");
}
static void finish_state_restore(CPUState *cpu)
{
    CHECK(state_loaded && state_refusals==8 && !native_load_calls);
    CHECK(lq_tcg_clock_publish_completed_single(cpu)==0);
    LqTcgClockSample sample;CHECK(lq_tcg_clock_capture(cpu,&sample)==0 && !sample.bias_ns);
    LqClock expected=sample.own;
    if(sample.mode==LQ_TCG_CLOCK_LEGACY)
        CHECK(lq_clock_init_ratio(&expected,(int64_t)(sample.legacy_own_ns*1000),62500,1));
    LqClock after=expected;
    CHECK(lq_clock_advance(&after,1));
    fprintf(stderr,"ARM core state finish: align-idle\n");
    CHECK(lq_tcg_clock_idle(cpu,&expected,&after,1125000,true)==0);
    fprintf(stderr,"ARM core state finish: load-after-reset\n");
    CHECK(lq_tcg_arm_restore(&runner,saved_state,saved_state_size)==0);
    LqTcgArmSnapshotState plan;
    CHECK(lq_tcg_arm_snapshot_state(&runner,saved_state,saved_state_size,&plan)==0);
    CHECK(plan.controllers.shift_ns==750 && plan.controllers.timer_expiry==2125);
    g_free(saved_state);saved_state=NULL;
    puts("ARM core state restore: afterReset=1 epochShiftNs=750 timerExpiryNs=2125");
    CHECK(lq_tcg_clock_capture(cpu,&sample)==0);
    expected=sample.own;
    if(sample.mode==LQ_TCG_CLOCK_LEGACY)
        CHECK(lq_clock_init_ratio(&expected,(int64_t)(sample.legacy_own_ns*1000),62500,1));
    after=expected;
    CHECK(lq_clock_advance(&after,16));uint64_t raw=icount_get_raw();
    fprintf(stderr,"ARM core state finish: native-idle\n");
    CHECK(lq_tcg_clock_idle_native(cpu,&expected,&after,2125000,true)==0);
    CHECK((uint64_t)icount_get_raw()==raw && qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL)==2125);
    fprintf(stderr,"ARM core state finish: dispatch-native-timers\n");
    qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL);
    ARMv7MState *system=ARMV7M(OBJECT(ARM_CPU(cpu)->env.nvic)->parent);
    fprintf(stderr,"ARM core state finish: check-native-pending\n");
    CHECK(system->nvic.vectors[ARMV7M_EXCP_SYSTICK].pending && (system->systick[M_REG_NS].control&(1u<<16)));
    CHECK(system->nvic.vectpending==ARMV7M_EXCP_SYSTICK && (cpu->interrupt_request&CPU_INTERRUPT_HARD));
    fprintf(stderr,"ARM core state finish: release-clock-hold\n");
    CHECK(lq_tcg_clock_hold_native_warp(cpu,false)==0 && !lq_tcg_clock_warp_held());
    uint8_t count[4];
    fprintf(stderr,"ARM core state finish: read-dwt\n");
    CHECK(address_space_read(cpu_get_address_space(cpu,0),0xe0001004,MEMTXATTRS_UNSPECIFIED,count,4)==MEMTX_OK);
    CHECK(ldl_le_p(count)==139);
    puts("ARM core state restore suite: rejected=8 sameEpoch=1 pastEpoch=1 replayedIrq=1 timerFiredNs=2125 nativeLoads=0");
}
