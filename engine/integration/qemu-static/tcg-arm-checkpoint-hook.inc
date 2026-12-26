/* Test-only owner hook, appended after arm_checkpoint.inc. Never ship it.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static uint64_t checkpoint_test_token;
static unsigned checkpoint_test_checks;
#define CP_CHECK(c) do {if(!(c)){fprintf(stderr,"checkpoint assertion %d: %s\n",__LINE__,#c);fflush(stderr);ExitProcess(72);}++checkpoint_test_checks;}while(0)

static int checkpoint_test_command(LqTcgArmInstance *in,LqClock *out,uint64_t *physical,bool *handled)
{
    char command[32];DWORD n=GetEnvironmentVariableA("LQEMU_TEST_ARM_CHECKPOINT",command,sizeof(command));
    *handled=n!=0;if(!n)return 0;
    CP_CHECK(n<sizeof(command) && SetEnvironmentVariableA("LQEMU_TEST_ARM_CHECKPOINT",NULL));
    uint64_t saved_cycles=in->io.cycles;uint32_t saved_pc=ARM_CPU(in->cpu)->env.regs[15];
    unsigned was_deferred=arm_checkpoint && arm_checkpoint->deferred;
    if(!strcmp(command,"begin")){
        uint64_t token=99;
        const int refused=lq_tcg_arm_checkpoint_begin(in,1,&token);
        if(refused!=-ENOSPC){
            size_t bytes=0;CP_CHECK(!lq_tcg_arm_save(&in->runner,NULL,0,&bytes));
            uint8_t *blob=g_malloc(bytes);CP_CHECK(!lq_tcg_arm_save(&in->runner,blob,bytes,&bytes));
            LqTcgArmSnapshotState *diagnostic=g_new0(LqTcgArmSnapshotState,1);
            const int decoded=lq_tcg_arm_snapshot_state(&in->runner,blob,bytes,diagnostic);
            fprintf(stderr,"checkpoint begin status=%d decoded=%d nativeException=%d service=%u control=%u timer=%u dwt=%u\n",
                refused,decoded,in->cpu->exception_index,diagnostic->pending_service,diagnostic->control_requests,
                diagnostic->controllers.timer_enabled,diagnostic->controllers.dwt_control);
            g_free(diagnostic);g_free(blob);
        }
        CP_CHECK(refused==-ENOSPC && token==99 && !arm_checkpoint);
        CP_CHECK(lq_tcg_arm_checkpoint_begin(in,16*1024*1024,&checkpoint_test_token)==0);
    }else if(!strcmp(command,"inspect") || !strcmp(command,"blocked-commit")){
        CP_CHECK(arm_checkpoint && arm_checkpoint->instance==in);
        uint64_t token=99;
        CP_CHECK(lq_tcg_arm_checkpoint_begin(in,16*1024*1024,&token)==-EBUSY && token==99);
        CP_CHECK(lq_tcg_arm_checkpoint_resolve(in,checkpoint_test_token+1,false)==-EINVAL);
        if(!strcmp(command,"blocked-commit"))
            CP_CHECK(lq_tcg_arm_checkpoint_resolve(in,checkpoint_test_token,true)==-EAGAIN);
        CP_CHECK(in->io.cycles==saved_cycles && ARM_CPU(in->cpu)->env.regs[15]==saved_pc);
    }else{
        CP_CHECK(!strcmp(command,"abort") || !strcmp(command,"commit"));
        const int exit_before=qatomic_read(&in->runner.exit_requested);
        CP_CHECK(exit_before);
        CP_CHECK(lq_tcg_arm_checkpoint_resolve(in,checkpoint_test_token,!strcmp(command,"commit"))==0);
        CP_CHECK(qatomic_read(&in->runner.exit_requested)==exit_before);
        CP_CHECK(lq_tcg_arm_checkpoint_resolve(in,checkpoint_test_token,false)==-EINVAL);
    }
    if(arm_checkpoint){
        const LqTcgArmSnapshotState *p=&arm_checkpoint->plan;
        *out=p->saved_clock.own;
        CP_CHECK(in->io.cycles>=p->cpu.cycles && lq_clock_advance(out,in->io.cycles-p->cpu.cycles));
        *physical=in->config.clock_hz;
        was_deferred=arm_checkpoint->deferred;
        /* All guest MMIO must be stopped, including the private PPB. */
        CP_CHECK(in->core && !memcmp(&ARM_CPU(in->cpu)->env.regs[15],&saved_pc,sizeof(saved_pc)));
    }else CP_CHECK(frequency_locked(in,0,false,out,physical)==0);
    printf("armCheckpoint={\"operation\":\"%s\",\"cycles\":%" PRIu64 ",\"ownPs\":%" PRId64 ",\"phase\":%" PRIu64 ",\"denominator\":%" PRIu64 ",\"deferredMmio\":%u,\"checks\":%u}\n",
        command,in->io.cycles,out->now_ps,out->phase,out->hz,was_deferred,checkpoint_test_checks);
    fflush(stdout);return 0;
}
