/* Test-only timer tie observer and owner commands. SPDX-License-Identifier: GPL-3.0-or-later */
static QEMUTimer *active_systick_witness;
static LqTcgArmInstance *active_systick_instance;
static unsigned active_systick_calls,active_systick_order;
static uint64_t active_systick_token;
static int64_t active_systick_expiry;
#define TIMER_CHECK(c) do{if(!(c)){fprintf(stderr,"active SysTick assertion %d: %s\n",__LINE__,#c);fflush(stderr);ExitProcess(73);}}while(0)
static void active_systick_observe(void *opaque)
{
    LqTcgArmInstance *in=opaque;ARMv7MState *sys=NULL;
    TIMER_CHECK(!lq_tcg_arm_snapshot_context(&in->runner,&sys));
    ++active_systick_calls;
    /* A ptimer boundary can reload without asserting SysTick. Observe the
     * actual queue callback, not COUNTFLAG, to distinguish equal-time order. */
    active_systick_order+=lq_test_ptimer_last(sys->systick[M_REG_NS].ptimer)>=active_systick_expiry;
}
static void active_systick_install(LqTcgArmInstance *in)
{
    TIMER_CHECK(!active_systick_witness);
    size_t bytes=0;TIMER_CHECK(!lq_tcg_arm_save(&in->runner,NULL,0,&bytes));
    uint8_t *blob=g_malloc(bytes);TIMER_CHECK(!lq_tcg_arm_save(&in->runner,blob,bytes,&bytes));
    LqTcgArmSnapshotState *plan=g_new0(LqTcgArmSnapshotState,1);
    TIMER_CHECK(!lq_tcg_arm_snapshot_state(&in->runner,blob,bytes,plan));
    TIMER_CHECK(plan->controllers.timer_enabled && !(plan->controllers.systick_control&(1u<<16)));
    active_systick_instance=in;
    active_systick_expiry=plan->controllers.timer_expiry;
    active_systick_witness=timer_new_ns(QEMU_CLOCK_VIRTUAL,active_systick_observe,in);
    timer_mod_ns(active_systick_witness,plan->controllers.timer_expiry);
    g_free(plan);g_free(blob);
}
static int active_timer_command(LqTcgArmInstance *in,LqClock *out,uint64_t *physical,bool *handled)
{
    char command[32];DWORD n=GetEnvironmentVariableA("LQEMU_TEST_ACTIVE_SYSTICK",command,sizeof(command));
    *handled=n!=0;if(!n)return 0;
    TIMER_CHECK(n<sizeof(command) && SetEnvironmentVariableA("LQEMU_TEST_ACTIVE_SYSTICK",NULL));
    if(!strcmp(command,"baseline") || !strcmp(command,"begin")){
        active_systick_install(in);
        if(!strcmp(command,"begin")){
            TIMER_CHECK(!lq_tcg_arm_checkpoint_begin(in,16*1024*1024,&active_systick_token));
            TIMER_CHECK(arm_checkpoint->maximum_cycles && arm_checkpoint->maximum_cycles<4096);
            char count[32];snprintf(count,sizeof(count),"%" PRIu64,arm_checkpoint->maximum_cycles);
            TIMER_CHECK(SetEnvironmentVariableA("LQEMU_TEST_SYSTICK_MAXIMUM",count));
        }
    }else if(!strcmp(command,"inspect")){
        TIMER_CHECK(arm_checkpoint && active_systick_instance==in && !active_systick_calls);
        TIMER_CHECK(in->io.cycles==arm_checkpoint->plan.cpu.cycles+arm_checkpoint->maximum_cycles);
        ARMv7MState *sys=NULL;TIMER_CHECK(!lq_tcg_arm_snapshot_context(&in->runner,&sys));
        TIMER_CHECK(!lq_tcg_arm_checkpoint_ptimer_unchanged(sys->systick[M_REG_NS].ptimer,&arm_checkpoint->plan.controllers));
        TIMER_CHECK(!(sys->systick[M_REG_NS].control&(1u<<16)));
    }else if(!strcmp(command,"abort") || !strcmp(command,"commit")){
        TIMER_CHECK(qatomic_read(&in->runner.exit_requested));
        TIMER_CHECK(!lq_tcg_arm_checkpoint_resolve(in,active_systick_token,!strcmp(command,"commit")));
        TIMER_CHECK(qatomic_read(&in->runner.exit_requested));
        if(!strcmp(command,"abort"))TIMER_CHECK(!active_systick_calls && timer_pending(active_systick_witness));
        else{
            qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL);
            TIMER_CHECK(active_systick_calls==1 && active_systick_order==1);
            ARMv7MState *sys=NULL;TIMER_CHECK(!lq_tcg_arm_snapshot_context(&in->runner,&sys));
            TIMER_CHECK((sys->systick[M_REG_NS].control&(1u<<16)) && sys->nvic.vectors[15].pending);
        }
    }else{
        TIMER_CHECK(!strcmp(command,"finish") && !arm_checkpoint);
        TIMER_CHECK(active_systick_calls==1 && active_systick_order==1);
        timer_del(active_systick_witness);timer_free(active_systick_witness);active_systick_witness=NULL;
    }
    if(arm_checkpoint){
        *out=arm_checkpoint->plan.saved_clock.own;
        TIMER_CHECK(lq_clock_advance(out,in->io.cycles-arm_checkpoint->plan.cpu.cycles));
        *physical=in->config.clock_hz;
    }else TIMER_CHECK(!frequency_locked(in,0,false,out,physical));
    printf("activeSysTick={\"operation\":\"%s\",\"cycles\":%" PRIu64 ",\"ownPs\":%" PRId64 ",\"phase\":%" PRIu64 ",\"witnessCalls\":%u,\"ordered\":%u}\n",
        command,in->io.cycles,out->now_ps,out->phase,active_systick_calls,active_systick_order);
    fflush(stdout);return 0;
}
