/* Optional public clock capability, real native instruction and SysTick path.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/cpu_clock.h"
static const LqCpuClockApi *frequency_api;
static void frequency_one(void)
{
    for(unsigned i=0;i<32;++i){LqCpuCheckedRun run;
        CHECK(public_api->run(public_cpu,1,&run)==0 && run.has_stop && !run.time_status);
        CHECK(run.result.cycles==run.result.instructions && run.result.cycles<=1);
        if(run.result.cycles)return;
        CHECK(run.result.stop==LQ_STOP_EXIT);
    }CHECK(false);
}
static bool frequency_same_instant(const LqCpuClockState *a,const LqCpuClockState *b)
{
    return a->now_ps==b->now_ps && (__uint128_t)a->phase*b->denominator==(__uint128_t)b->phase*a->denominator;
}
static void *frequency_foreign(void *opaque)
{
    LqCpuClockState out,before;memset(&out,0x5a,sizeof(out));before=out;
    CHECK(frequency_api->get(public_cpu,&out)==-EPERM && !memcmp(&out,&before,sizeof(out)));
    CHECK(frequency_api->set_hz(public_cpu,8000000,&out)==-EPERM && !memcmp(&out,&before,sizeof(out)));return NULL;
}
static LqCpuClockState frequency_change(uint64_t hz)
{
    LqCpuClockState before,after;CHECK(frequency_api->get(public_cpu,&before)==0);
    const uint64_t cycles=public_cycles(),raw=icount_get_raw();
    CHECK(frequency_api->set_hz(public_cpu,hz,&after)==0 && after.frequency_hz==hz);
    CHECK(frequency_same_instant(&before,&after));
    CHECK((__uint128_t)after.period_num*hz==(__uint128_t)LQ_PS_PER_SECOND*after.denominator);
    CHECK(public_cycles()==cycles && (uint64_t)icount_get_raw()==raw);return after;
}
static void frequency_write32(uint32_t address,uint32_t value)
{
    const uint8_t code[]={3,0x48,4,0x49,1,0x60,0x30,0xbf};uint8_t literal[8];
    stl_le_p(literal,address);stl_le_p(literal+4,value);
    CHECK(public_api->debug_access(public_cpu,0x780,(void *)code,sizeof(code),true)==0);
    CHECK(public_api->debug_access(public_cpu,0x790,literal,sizeof(literal),true)==0);
    CHECK(public_api->set_reg(public_cpu,15,0x781)==0);for(unsigned i=0;i<3;++i)frequency_one();
}
static void public_frequency_test(ARMv7MState *system,uint64_t initial_hz)
{
    CHECK(!lq_cpu_clock_api(NULL,1) && !lq_cpu_clock_api("missing",1) && !lq_cpu_clock_api("tcg-arm",2));
    frequency_api=lq_cpu_clock_api("tcg-arm",1);CHECK(frequency_api && frequency_api->get && frequency_api->set_hz);
    LqCpuClockState state,before;memset(&state,0x5a,sizeof(state));before=state;
    CHECK(frequency_api->get(NULL,&state)==-EINVAL && !memcmp(&state,&before,sizeof(state)));
    if(frequency_api->get(public_cpu,&state)==-ENOTSUP){
        CHECK(!memcmp(&state,&before,sizeof(state)) && frequency_api->set_hz(public_cpu,8000000,&state)==-ENOTSUP && !memcmp(&state,&before,sizeof(state)));
        printf("ARM public frequency: legacy=refused preserved=1\n");return;
    }
    CHECK(state.frequency_hz==initial_hz);QemuThread foreign;qemu_thread_create(&foreign,"frequency-foreign",frequency_foreign,NULL,QEMU_THREAD_JOINABLE);qemu_thread_join(&foreign);
    const uint64_t invalid[]={0,UINT64_MAX,LQ_PS_PER_SECOND+1};
    for(unsigned i=0;i<G_N_ELEMENTS(invalid);++i){LqCpuClockState current;CHECK(frequency_api->get(public_cpu,&current)==0);
        memset(&state,0x5a,sizeof(state));before=state;CHECK(frequency_api->set_hz(public_cpu,invalid[i],&state)==-EINVAL && !memcmp(&state,&before,sizeof(state)));
        CHECK(frequency_api->get(public_cpu,&state)==0 && frequency_same_instant(&state,&current) && state.frequency_hz==current.frequency_hz);}
    uint8_t nops[64];for(unsigned i=0;i<32;++i){nops[i*2]=0;nops[i*2+1]=0xbf;}
    CHECK(public_api->debug_access(public_cpu,0x700,nops,sizeof(nops),true)==0 && public_api->set_reg(public_cpu,15,0x701)==0);
    size_t needed=0;CHECK(public_api->save(public_cpu,NULL,0,&needed)==0 && needed);
    void *snapshot=g_malloc(needed);CHECK(public_api->save(public_cpu,snapshot,needed,&needed)==0);
    frequency_change(168000000);CHECK(public_api->set_reg(public_cpu,0,0x12345678)==0);
    CHECK(public_api->load(public_cpu,snapshot,needed)<0 && public_reg(0)==0x12345678);g_free(snapshot);
    frequency_one();CHECK(frequency_api->get(public_cpu,&before)==0 && before.phase);
    state=frequency_change(8000000);CHECK(state.phase && frequency_same_instant(&state,&before));
    needed=0;CHECK(public_api->save(public_cpu,NULL,0,&needed)==0 && needed);snapshot=g_malloc(needed);
    CHECK(public_api->save(public_cpu,snapshot,needed,&needed)==0 && public_api->load(public_cpu,snapshot,needed)==0);g_free(snapshot);
    frequency_one();
    state=frequency_change(16000000);CHECK(state.phase);frequency_one();
    state=frequency_change(168000000);CHECK(state.phase);frequency_one();frequency_change(16000000);
    frequency_write32(0xe000e014,999);frequency_write32(0xe000e018,0);frequency_write32(0xe000e010,7);
    frequency_one();CHECK(first_cpu->halted);bql_lock();uint64_t count=ptimer_get_count(system->systick[M_REG_NS].ptimer);bql_unlock();CHECK(count>900);
    frequency_change(8000000);bql_lock();CHECK(ptimer_get_count(system->systick[M_REG_NS].ptimer)==count && clock_get_hz(system->systick[M_REG_NS].cpuclk)==8000000);bql_unlock();
    const uint64_t cycles=public_cycles(),raw=icount_get_raw();LqCpuIdleResult idle;
    CHECK(public_api->idle(public_cpu,2000,&idle)==0 && idle.wakeup && idle.cycles>0 && idle.cycles<=1001);
    CHECK(public_cycles()==cycles+idle.cycles && (uint64_t)icount_get_raw()==raw);
    LqCpuCheckedRun sync;CHECK(public_api->run(public_cpu,0,&sync)>=0 && !sync.result.cycles);
    frequency_change(initial_hz);CHECK(public_api->reset(public_cpu,LQ_RESET_POWER)==0);
    printf("ARM public frequency: rational=1 exactPhase=1 frequency=1 systick=1 refused=preserved owner=1 snapshot=1\n");
}
