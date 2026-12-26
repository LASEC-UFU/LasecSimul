/* Test-only owner dispatch through clock capture. Never ship this hook.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/thread.h"
static uint64_t reservation_test_token;
static unsigned reservation_test_checks,reservation_test_refusals;
#define RES_CHECK(c) do {if(!(c)){fprintf(stderr,"reservation assertion %d: %s\n",__LINE__,#c);fflush(stderr);ExitProcess(71);}++reservation_test_checks;}while(0)

typedef struct ReservationTestState {
    LqClock own,global;
    double own_mirror,global_mirror,close_until,busy;
    int64_t raw,bias,warp,budget,extra,activity;
    uint64_t rate,token,serial;
    CPUState *active;
    uint32_t decr;
    int exit_request;
    unsigned depth;
    bool waiting,speculating;
} ReservationTestState;

static ReservationTestState reservation_test_state(CPUState *cpu)
{
    ReservationTestState s;memset(&s,0,sizeof(s));
    s.own=lq_clock_read(lq_cpu_clock_storage(cpu));s.global=lq_clock_read(&lq_global_clock);
    s.own_mirror=*icount_cpu_clock(cpu);s.global_mirror=icount_global_ns;
    s.close_until=icount_close_until_ns;s.busy=icount_cpu_busy_ns[cpu->cpu_index];
    s.raw=icount_get_raw();s.bias=qatomic_read_i64(&timers_state.qemu_icount_bias);
    s.warp=timers_state.vm_clock_warp_start;s.budget=cpu->icount_budget;s.extra=cpu->icount_extra;
    s.activity=icount_cpu_insns[cpu->cpu_index];s.rate=qatomic_read(&lq_rate_generation);
    s.token=lq_clock_reservation.token;s.serial=lq_clock_reservation.serial;s.active=lq_clock_reservation.cpu;
    s.decr=cpu->neg.icount_decr.u32;s.exit_request=qatomic_read(&cpu->exit_request);
    s.depth=qatomic_read(&lq_restore_warp_depth);s.waiting=qatomic_read(&icount_cpu_waiting[cpu->cpu_index]);
    s.speculating=icount_speculating;return s;
}

static void reservation_test_refuse(CPUState *cpu,uint64_t token,int expected)
{
    ReservationTestState before=reservation_test_state(cpu);
    RES_CHECK(lq_tcg_clock_resolve(cpu,token,false)==expected);
    ReservationTestState after=reservation_test_state(cpu);
    RES_CHECK(!memcmp(&before,&after,sizeof(before)));++reservation_test_refusals;
}

typedef struct ReservationForeign {CPUState *cpu;uint64_t token;} ReservationForeign;
static void *reservation_test_foreign(void *opaque)
{
    ReservationForeign *s=opaque;uint64_t token=99;
    RES_CHECK(lq_tcg_clock_reserve(s->cpu,&token)==-EINVAL && token==99);
    RES_CHECK(lq_tcg_clock_resolve(s->cpu,s->token,false)==-EINVAL);return NULL;
}
static void reservation_test_timer(void *opaque)
{(void)opaque;RES_CHECK(0);}

static void reservation_test_preflight(CPUState *cpu)
{
    ReservationTestState before=reservation_test_state(cpu);uint64_t token=99;
    RES_CHECK(lq_tcg_clock_reserve(cpu,NULL)==-EINVAL);
    RES_CHECK(lq_tcg_clock_reserve(NULL,&token)==-EINVAL && token==99);
    RES_CHECK(lq_tcg_clock_resolve(cpu,1,false)==-EINVAL);
    qatomic_set(&cpu->running,true);
    RES_CHECK(lq_tcg_clock_reserve(cpu,&token)==-EINVAL && token==99);
    qatomic_set(&cpu->running,false);
    cpu->icount_budget=1;
    RES_CHECK(lq_tcg_clock_reserve(cpu,&token)==-EBUSY && token==99);cpu->icount_budget=0;
    bql_unlock();RES_CHECK(lq_tcg_clock_reserve(cpu,&token)==-EINVAL && token==99);bql_lock();
    int index=cpu->cpu_index;cpu->cpu_index=ICOUNT_CPU_CLOCKS;
    RES_CHECK(lq_tcg_clock_reserve(cpu,&token)==-ENOTSUP && token==99);cpu->cpu_index=index;
    ReservationTestState after=reservation_test_state(cpu);RES_CHECK(!memcmp(&before,&after,sizeof(before)));
    QEMUTimer *timer=timer_new_ns(QEMU_CLOCK_VIRTUAL,reservation_test_timer,NULL);
    timer_mod(timer,qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL)+1000);
    /* Enqueueing a timer itself may notify/kick the CPU. The refused reserve
     * must preserve the state AFTER that legitimate producer action. */
    ReservationTestState timer_before=reservation_test_state(cpu);
    RES_CHECK(lq_tcg_clock_reserve(cpu,&token)==-ENOTSUP && token==99 && timer_pending(timer));
    after=reservation_test_state(cpu);RES_CHECK(!memcmp(&timer_before,&after,sizeof(after)));
    timer_del(timer);timer_free(timer);
    RES_CHECK(lq_clock_reservation.serial==before.serial);
    reservation_test_refusals+=8;
}

static void reservation_test_live_refusals(CPUState *cpu)
{
    uint64_t token=99;ReservationTestState before=reservation_test_state(cpu);
    RES_CHECK(lq_tcg_clock_reserve(cpu,&token)==-EBUSY && token==99);
    reservation_test_refuse(cpu,0,-EINVAL);
    reservation_test_refuse(cpu,reservation_test_token+1,-EINVAL);
    ReservationForeign f={cpu,reservation_test_token};QemuThread thread;
    qemu_thread_create(&thread,"reservation-foreign",reservation_test_foreign,&f,QEMU_THREAD_JOINABLE);
    RES_CHECK(qemu_thread_join(&thread)==NULL);
    qatomic_set_i64(&timers_state.qemu_icount_bias,before.bias+1);
    reservation_test_refuse(cpu,reservation_test_token,-EXDEV);
    qatomic_set_i64(&timers_state.qemu_icount_bias,before.bias);
    qatomic_set(&lq_rate_generation,before.rate+2);
    reservation_test_refuse(cpu,reservation_test_token,-EXDEV);qatomic_set(&lq_rate_generation,before.rate);
    timers_state.vm_clock_warp_start=before.warp+1;
    reservation_test_refuse(cpu,reservation_test_token,-EXDEV);timers_state.vm_clock_warp_start=before.warp;
    icount_global_ns=before.global_mirror+1;
    reservation_test_refuse(cpu,reservation_test_token,-EXDEV);icount_global_ns=before.global_mirror;
    LqClock changed=before.global;++changed.now_ps;lq_clock_store(&lq_global_clock,&changed);
    reservation_test_refuse(cpu,reservation_test_token,-EXDEV);lq_clock_store(&lq_global_clock,&before.global);
    changed=before.own;changed.phase=changed.hz;lq_cpu_clock_store(cpu,&changed);
    reservation_test_refuse(cpu,reservation_test_token,-EXDEV);lq_cpu_clock_store(cpu,&before.own);
    icount_speculating=false;reservation_test_refuse(cpu,reservation_test_token,-EBUSY);icount_speculating=true;
    qatomic_set(&lq_restore_warp_depth,before.depth+1);
    reservation_test_refuse(cpu,reservation_test_token,-EBUSY);qatomic_set(&lq_restore_warp_depth,before.depth);
    ReservationTestState after=reservation_test_state(cpu);RES_CHECK(!memcmp(&before,&after,sizeof(before)));
    reservation_test_refusals+=3; /* nested begin and two foreign operations */
}

int lq_tcg_clock_capture(CPUState *cpu,LqTcgClockSample *out)
{
    char command[32];DWORD size=GetEnvironmentVariableA("LQEMU_TEST_CLOCK_RESERVATION",command,sizeof(command));
    if(!size)return lq_tcg_clock_capture_uninstrumented(cpu,out);
    RES_CHECK(size<sizeof(command) && out);
    RES_CHECK(SetEnvironmentVariableA("LQEMU_TEST_CLOCK_RESERVATION",NULL));
    int status=0;
    if(!strcmp(command,"begin")){
        reservation_test_preflight(cpu);
        status=lq_tcg_clock_reserve(cpu,&reservation_test_token);RES_CHECK(!status);
        *out=lq_clock_reservation.saved;
    }else if(!strcmp(command,"inspect")){
        reservation_test_live_refusals(cpu);
        *out=lq_clock_reservation.saved;out->own=lq_clock_read(lq_cpu_clock_storage(cpu));
    }else{
        RES_CHECK(!strcmp(command,"abort") || !strcmp(command,"commit"));
        const ReservationTestState before=reservation_test_state(cpu);
        RES_CHECK(before.exit_request || (before.decr>>16));
        status=lq_tcg_clock_resolve(cpu,reservation_test_token,!strcmp(command,"commit"));RES_CHECK(!status);
        RES_CHECK(cpu->neg.icount_decr.u32==before.decr && qatomic_read(&cpu->exit_request)==before.exit_request);
        RES_CHECK(icount_get_raw()==before.raw && icount_cpu_insns[cpu->cpu_index]==before.activity &&
            icount_cpu_busy_ns[cpu->cpu_index]==before.busy);
        RES_CHECK(qatomic_read(&lq_restore_warp_depth)+1==before.depth);
        reservation_test_refuse(cpu,reservation_test_token,-EINVAL);
        RES_CHECK(!lq_tcg_clock_capture_uninstrumented(cpu,out));
    }
    LqClock global=lq_clock_read(&lq_global_clock);
    printf("clockReservation={\"operation\":\"%s\",\"ownPs\":%" PRId64 ",\"phase\":%" PRIu64 ",\"denominator\":%" PRIu64 ",\"globalPs\":%" PRId64 ",\"globalPhase\":%" PRIu64 ",\"raw\":%" PRId64 ",\"checks\":%u,\"refusals\":%u}\n",
        command,out->own.now_ps,out->own.phase,out->own.hz,global.now_ps,global.phase,icount_get_raw(),reservation_test_checks,reservation_test_refusals);
    fflush(stdout);return status;
}
