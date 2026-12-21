/* Public v2 client; native access below is limited to lifecycle witnesses.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static const LqCpuEngineChecked *public_api;
static LqCpu *public_cpu;
static uint64_t public_guest;
static unsigned public_reads,public_writes,public_reentries;
static uint32_t public_read(void *opaque,uint32_t address,unsigned size,uint64_t cycle,LqMmioResult *result)
{
    CHECK(address==0x40000000 && size==4 && cycle==7);++public_reads;
    printf("ARM public MMIO: write=0 cycle=%" PRIu64 " value=99\n",cycle);return 99;
}
static void public_write(void *opaque,uint32_t address,uint32_t value,unsigned size,uint64_t cycle,LqMmioResult *result)
{
    CHECK(address==0x40000000 && size==4 && cycle==6 && value==42);++public_writes;
    uint64_t counter=123;int status=public_api->cycles(public_cpu,&counter);
    CHECK((status==-EBUSY || status==-EINVAL) && counter==123);++public_reentries;
    printf("ARM public MMIO: write=1 cycle=%" PRIu64 " value=42\n",cycle);
}
static uint64_t public_reg(unsigned reg)
{
    uint64_t value=0;unsigned bits=0;
    CHECK(public_api->get_reg(public_cpu,reg,&value,&bits)==0 && bits==32);return value;
}
static uint64_t public_cycles(void)
{
    uint64_t value=0;CHECK(public_api->cycles(public_cpu,&value)==0);return value;
}
static void public_to(unsigned instructions,LqStop stop,unsigned budget)
{
    unsigned completed=0;
    for(unsigned attempt=0;attempt<32;++attempt) {
        LqCpuCheckedRun answer;
        CHECK(public_api->run(public_cpu,budget-completed,&answer)==0 && answer.has_stop && !answer.time_status);
        CHECK(answer.result.cycles==answer.result.instructions);
        completed+=answer.result.instructions;public_guest+=answer.result.instructions;
        CHECK(completed<=instructions);
        if(answer.result.stop==stop){CHECK(completed==instructions);return;}
        CHECK(answer.result.stop==LQ_STOP_EXIT);
    }
    CHECK(false);
}
static void public_write32(uint32_t address,uint32_t value)
{
    uint8_t code[]={1,0x48,2,0x49,8,0x60,0xfe,0xe7};uint8_t literals[8];
    stl_le_p(literals,value);stl_le_p(literals+4,address);
    CHECK(public_api->debug_access(public_cpu,0x600,code,sizeof(code),true)==0);
    CHECK(public_api->debug_access(public_cpu,0x608,literals,sizeof(literals),true)==0);
    CHECK(public_api->set_reg(public_cpu,15,0x601)==0);public_to(3,LQ_STOP_BUDGET,3);
}
static void *public_foreign(void *opaque)
{
    uint64_t value=123;unsigned bits=777;
    CHECK(public_api->get_reg(public_cpu,0,&value,&bits)==-EPERM && value==123 && bits==777);
    return (void *)(uintptr_t)public_api->request_exit(public_cpu);
}
#include "tcg-arm-frequency-test.inc"
static int run_public_engine(void)
{
    bool was_fiber=IsThreadAFiber();
    __wrap_lq_tcg_host_region_ops=__real_lq_tcg_host_region_ops;
    CHECK(!lq_cpu_engine("tcg-arm") && !lq_cpu_engine_checked("tcg-arm",1));
    CHECK(!lq_cpu_engine_checked(NULL,2) && !lq_cpu_engine_checked("missing",2));
    public_api=lq_cpu_engine_checked("tcg-arm",LQ_CPU_CHECKED_API_VERSION);CHECK(public_api);
    CHECK(public_api->api_version==2 && !strcmp(public_api->models[0],"cortex-m4f") && !public_api->models[1]);
    CHECK(!public_api->cycles_per_instruction_exact && public_api->exclusive_native_runtime);
    CHECK(public_api->create && public_api->start && public_api->close && public_api->reset && public_api->map && public_api->run &&
          public_api->request_exit && public_api->set_irq && public_api->cycles && public_api->get_reg && public_api->set_reg &&
          public_api->debug_access && public_api->breakpoint && public_api->watchpoint && public_api->invalidate &&
          public_api->save && public_api->load && public_api->idle);
    LqCpuHost host={NULL,public_read,public_write};
    LqCpuCreateInfo info={2,"cortex-m4f",chip_profile_image,sizeof(chip_profile_image)};
    public_cpu=(void *)(uintptr_t)1;info.api_version=1;
    CHECK(public_api->create(&info,&host,&public_cpu)==-EINVAL && public_cpu==(void *)(uintptr_t)1);
    info.api_version=2;info.model="cortex-m3";
    CHECK(public_api->create(&info,&host,&public_cpu)==-ENOTSUP && public_cpu==(void *)(uintptr_t)1);
    info.model="cortex-m4f";CHECK(public_api->create(&info,&host,&public_cpu)==0);
    CHECK(!public_api->request_exit(public_cpu));CHECK(public_api->close(&public_cpu)==0 && !public_cpu);
    uint8_t *image=g_memdup2(chip_profile_image,sizeof(chip_profile_image));info.descriptor=image;
    CHECK(public_api->create(&info,&host,&public_cpu)==0);memset(image,0,info.descriptor_size);g_free(image);
    LqCpuCheckedRun untouched,before;memset(&untouched,0x5a,sizeof(untouched));memcpy(&before,&untouched,sizeof(before));
    CHECK(public_api->run(public_cpu,1,&untouched)==-EBUSY && !memcmp(&untouched,&before,sizeof(before)));
    const char *failure=getenv("LASECSIMUL_LQEMU_RUNTIME_FAILURE");unsigned stage=failure?strtoul(failure,NULL,10):0;
    empty_fault=stage;int started=public_api->start(public_cpu);
    if(stage) {
        CHECK(started==-EIO && !empty_fault && !public_api->request_exit(public_cpu));
        CHECK(public_api->run(public_cpu,1,&untouched)==-EBUSY && !memcmp(&untouched,&before,sizeof(before)));
        int64_t deadline=g_get_monotonic_time()+5000000;int status;
        do {status=public_api->close(&public_cpu);if(!status)break;CHECK(public_cpu && (status==-EAGAIN || status==-EBUSY));CHECK(g_get_monotonic_time()<deadline);g_usleep(1000);} while(true);
        CHECK(!public_cpu && !first_cpu && !current_cpu && !lq_tcg_runtime_live_graphs() && qatomic_read(&callback_joins)==1);
        CHECK(IsThreadAFiber()==was_fiber);
        printf("ARM public failure complete: stage=%u handleCleared=1 graphs=0 cpu=0 joined=1 guest=0\n",stage);return 0;
    }
    CHECK(started==0 && public_api->start(public_cpu)==-EALREADY);
    info.descriptor=chip_profile_image;LqCpu *competing=NULL;
    CHECK(public_api->create(&info,&host,&competing)==0 && public_api->start(competing)==-EBUSY);
    CHECK(public_api->close(&competing)==0 && !competing);
    CPUState *native=first_cpu;CHECK(native && current_cpu==native);
    uint64_t expected_hz=strtoull(getenv("LASECSIMUL_LQEMU_PUBLIC_HZ"),NULL,10);
    bql_lock();LqTcgClockSample frequency;CHECK(lq_tcg_clock_capture(native,&frequency)==0);
    if(frequency.mode==LQ_TCG_CLOCK_RATIONAL) {
        CHECK((__uint128_t)frequency.own.period_num*expected_hz==(__uint128_t)LQ_PS_PER_SECOND*frequency.own.hz);
    } else CHECK(frequency.legacy_period_ps==1e12/expected_hz);
    bql_unlock();
    ARMv7MState *system=ARMV7M(OBJECT(ARM_CPU(native)->env.nvic)->parent);
    Object *pin=OBJECT(system)->parent;CHECK(pin);object_ref(pin);
    qatomic_set(&watched_free[0],(uintptr_t)native);qatomic_set(&watched_free[4],(uintptr_t)pin);
    qatomic_set(&watched_free[18],(uintptr_t)public_cpu);
    uint8_t *flash=g_malloc0(4096),*ram=g_malloc0(128*1024);
    stl_le_p(flash,0x2001f000);stl_le_p(flash+4,0x101);stl_le_p(flash+60,0x201);stl_le_p(flash+64,0x201);
    const uint8_t main_code[]={41,0x20,1,0x30,4,0x49,8,0x60,0x0a,0x68,0x30,0xbf,1,0x34,0xfe,0xe7};
    const uint8_t handler[]={1,0x35,0x70,0x47};memcpy(flash+0x100,main_code,sizeof(main_code));
    memcpy(flash+0x200,handler,sizeof(handler));stl_le_p(flash+0x118,0x40000000);
    CHECK(public_api->map(public_cpu,0,4096,flash,5)==0);
    CHECK(public_api->map(public_cpu,0x20000000,128*1024,ram,7)==0);
    CHECK(public_api->map(public_cpu,0x40000000,4,NULL,3)==0);
    CHECK(public_api->reset(public_cpu,LQ_RESET_POWER)==0);
    QemuThread foreign;qemu_thread_create(&foreign,"public-exit",public_foreign,NULL,QEMU_THREAD_JOINABLE);
    CHECK(qemu_thread_join(&foreign)==(void *)(uintptr_t)1);
    public_to(0,LQ_STOP_EXIT,0);
    public_write32(0xe000e100,1);CHECK(public_api->set_reg(public_cpu,15,0x101)==0);
    public_to(6,LQ_STOP_SLEEP,6);CHECK(public_reads==1 && public_writes==1 && public_reentries==1);
    CHECK(public_api->set_irq(public_cpu,0,true)==0 && public_api->set_irq(public_cpu,0,false)==0);
    public_to(3,LQ_STOP_BUDGET,3);CHECK(public_reg(5)==1 && public_cycles()==12);
    public_force_service=true;LqCpuCheckedRun service;
    CHECK(public_api->run(public_cpu,1,&service)==LQ_CPU_RUN_SERVICE && !service.has_stop && !service.time_status && service.native_service==0x6f6f && !service.result.instructions);
    size_t needed=0;CHECK(public_api->save(public_cpu,NULL,0,&needed)==0 && needed>288);
    uint8_t *saved=g_malloc(needed);CHECK(public_api->save(public_cpu,saved,needed,&needed)==0);
    CHECK(public_api->set_reg(public_cpu,0,0xaa)==0);ram[0]=0xa5;
    uint8_t *bad=g_memdup2(saved,needed);bad[0]^=1;
    CHECK(public_api->load(public_cpu,bad,needed)==-EBADMSG && public_reg(0)==0xaa);
    CHECK(public_api->load(public_cpu,saved,needed)==0 && public_reg(0)==42 && ram[0]==0xa5);g_free(bad);g_free(saved);
    uint32_t pc=public_reg(15);CHECK(public_api->breakpoint(public_cpu,pc,true)==0);
    public_to(0,LQ_STOP_BREAKPOINT,8);CHECK(public_api->breakpoint(public_cpu,pc,false)==0);
    uint8_t code[]={7,0x20,3,0x49,8,0x60,0,0xbf,0x30,0xbf},literal[4];stl_le_p(literal,0x20000004);
    CHECK(public_api->debug_access(public_cpu,0x400,code,sizeof(code),true)==0);
    CHECK(public_api->debug_access(public_cpu,0x410,literal,4,true)==0);
    CHECK(public_api->set_reg(public_cpu,15,0x401)==0);
    CHECK(public_api->watchpoint(public_cpu,0x20000004,4,2,true)==0);
    public_to(2,LQ_STOP_WATCHPOINT,32);CHECK(!ldl_le_p(ram+4));
    CHECK(public_api->watchpoint(public_cpu,0x20000004,4,2,false)==0);
    public_to(1,LQ_STOP_BUDGET,1);CHECK(ldl_le_p(ram+4)==7);
    CHECK(public_api->set_reg(public_cpu,15,0x401)==0);public_to(2,LQ_STOP_BUDGET,2);
    CHECK(public_api->set_reg(public_cpu,15,0x401)==0);flash[0x400]=9;
    CHECK(public_api->invalidate(public_cpu,0x400,2)==0);public_to(2,LQ_STOP_BUDGET,2);CHECK(public_reg(0)==9);
    public_to(1,LQ_STOP_BUDGET,1);public_to(2,LQ_STOP_SLEEP,2);CHECK(public_guest==22 && ldl_le_p(ram+4)==9);
    LqCpuIdleResult zero={0};uint64_t raw_before=icount_get_raw();
    CHECK(public_api->idle(public_cpu,0,&zero)==0 && !zero.cycles && !zero.wakeup);
    LqCpuIdleResult overflow={123,true};
    CHECK(public_api->idle(public_cpu,UINT64_MAX,&overflow)==-ERANGE && overflow.cycles==123 && overflow.wakeup);
    uint64_t cycles=public_cycles();LqCpuIdleResult bounded;
    CHECK(public_api->idle(public_cpu,2,&bounded)==0 && bounded.cycles==2 && !bounded.wakeup);
    CHECK(public_cycles()==cycles+bounded.cycles && (uint64_t)icount_get_raw()==raw_before);
    bql_lock();LqTcgClockSample phase;CHECK(lq_tcg_clock_capture(native,&phase)==0);
    if(phase.mode==LQ_TCG_CLOCK_RATIONAL)CHECK(lq_clock_compare(&phase.own,&phase.global)==0);
    bql_unlock();
    cycles=public_cycles();CHECK(public_api->reset(public_cpu,LQ_RESET_SYSTEM)==0 && public_cycles()==cycles);
    public_write32(0xe000e014,15);public_write32(0xe000e018,0);public_write32(0xe000e010,7);
    uint8_t wfi[]={0x30,0xbf};CHECK(public_api->debug_access(public_cpu,0x700,wfi,2,true)==0);
    CHECK(public_api->set_reg(public_cpu,15,0x701)==0);public_to(1,LQ_STOP_SLEEP,1);
    LqCpuIdleResult stopped={123,true};CHECK(public_api->request_exit(public_cpu));
    CHECK(public_api->idle(public_cpu,64,&stopped)==-EAGAIN && stopped.cycles==123 && stopped.wakeup);
    public_to(0,LQ_STOP_EXIT,0);
    uint64_t raw=icount_get_raw();cycles=public_cycles();LqCpuIdleResult idle={0};
    int idle_status=public_api->idle(public_cpu,64,&idle);
    if(idle_status || !idle.wakeup) {
        bql_lock();LqTcgClockSample sample={0};int sampled=lq_tcg_clock_capture(native,&sample);
        fprintf(stderr,"ARM public idle diagnostic: status=%d cycles=%" PRIu64 " wake=%d halted=%d exit=%d work=%d stopped=%d stop=%d timerControl=%u deadline=%" PRId64 " sample=%d mode=%u own=%" PRId64 " global=%" PRId64 " legacyOwn=%.9f legacyGlobal=%.9f\n",
            idle_status,idle.cycles,idle.wakeup,native->halted,qatomic_read(&native->exit_request),cpu_has_work(native),native->stopped,native->stop,
            system->systick[M_REG_NS].control,qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL,QEMU_TIMER_ATTR_ALL),sampled,sample.mode,sample.own.now_ps,sample.global.now_ps,sample.legacy_own_ns,sample.legacy_global_ns);
        bql_unlock();
    }
    CHECK(idle_status==0 && idle.cycles<=64 && idle.cycles && idle.wakeup);
    CHECK(public_cycles()==cycles+idle.cycles && (uint64_t)icount_get_raw()==raw);
    public_to(3,LQ_STOP_BUDGET,3);CHECK(public_reg(5)==1);
    public_write32(0xe000e010,0);
    CHECK(public_api->reset(public_cpu,LQ_RESET_POWER)==0 && public_cycles()==0 && ram[0]==0xa5);
    public_to(1,LQ_STOP_BUDGET,1);CHECK(public_guest==39 && public_cycles()==1 && !native->halted);
    if(atoi(getenv("LASECSIMUL_LQEMU_PUBLIC_FREQUENCY")))public_frequency_test(system,expected_hz);
    void *code_pointer=(void *)tcg_qemu_tb_exec;int status;int64_t deadline=g_get_monotonic_time()+5000000;
    do {status=public_api->close(&public_cpu);CHECK(public_cpu && (status==-EAGAIN || status==-EBUSY));if(status==-EBUSY)break;CHECK(g_get_monotonic_time()<deadline);g_usleep(1000);} while(true);
    CHECK(qatomic_read(&observed_free[0])==1 && !qatomic_read(&observed_free[4]) && !qatomic_read(&observed_free[18]));
    CHECK(!public_api->request_exit(public_cpu));bql_lock();object_unref(pin);bql_unlock();
    do {status=public_api->close(&public_cpu);if(!status)break;CHECK(public_cpu && (status==-EAGAIN || status==-EBUSY));CHECK(g_get_monotonic_time()<deadline);g_usleep(1000);} while(true);
    CHECK(!public_cpu && qatomic_read(&observed_free[4])==1 && qatomic_read(&observed_free[18])==1);
    MEMORY_BASIC_INFORMATION memory;CHECK(VirtualQuery(code_pointer,&memory,sizeof(memory))==sizeof(memory) && memory.State==MEM_FREE);
    CHECK(qatomic_read(&callback_joins)==1 && !native_load_calls && !lq_tcg_runtime_live_graphs() && IsThreadAFiber()==was_fiber);
    CHECK(ram[0]==0xa5 && flash[0x100]==41);g_free(ram);g_free(flash);CHECK(public_api->close(&public_cpu)==0);
    LqCpu *late=(void *)(uintptr_t)1;
    CHECK(public_api->create(&info,&host,&late)==-EBUSY && late==(void *)(uintptr_t)1);
    printf("ARM public engine complete: checks=%u api=2 guest=39 mmio=2 service=explicit systick=1 idleInstructions=0 handleFreed=1 graphFreed=1 joined=1 codeFreed=1\n",checks);
    return 0;
}
