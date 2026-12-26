/* Timer-bounded aggregate checkpoint fixture. SPDX-License-Identifier: GPL-3.0-or-later */
#define wmain snapshot_time_fixture_unused_main
#include "cpu_checked_snapshot_time_client.c"
#undef wmain
static LqCpuClockState timer_command(const char *name)
{CHECK(SetEnvironmentVariableA("LQEMU_TEST_ACTIVE_SYSTICK",name));return clock_state();}
static void execute_units(uint64_t count,uint64_t quantum)
{
    while(count){uint64_t before=cycles();run(count<quantum?count:quantum);uint64_t done=cycles()-before;CHECK(done && done<=count);count-=done;}
}
static void write32(uint32_t address,uint32_t value)
{
    const uint8_t code[]={1,0x48,2,0x49,8,0x60,0xfe,0xe7};uint8_t literals[8];
    put32(literals,value);put32(literals+4,address);
    CHECK(api->debug_access(cpu,0x600,(void *)code,sizeof(code),true)==0 &&
        api->debug_access(cpu,0x608,literals,sizeof(literals),true)==0 && api->set_reg(cpu,15,0x601)==0);
    run(3);
}
int wmain(int argc,wchar_t **argv)
{
    CHECK(argc==6);SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOOPENFILEERRORBOX);
    const int baseline=!wcscmp(argv[4],L"baseline"),commit=!wcscmp(argv[4],L"commit");
    CHECK(baseline || commit || !wcscmp(argv[4],L"abort"));
    HMODULE module=LoadLibraryExW(argv[1],NULL,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);CHECK(module);
    typedef const LqCpuEngineChecked *(*Lookup)(const char *,uint32_t);
    typedef const LqCpuClockApi *(*ClockLookup)(const char *,uint32_t);
    Lookup lookup=(Lookup)(void *)GetProcAddress(module,"lq_cpu_engine_checked");
    ClockLookup clock_lookup=(ClockLookup)(void *)GetProcAddress(module,"lq_cpu_clock_api");CHECK(lookup && clock_lookup);
    api=lookup("tcg-arm",2);clock_api=clock_lookup("tcg-arm",1);CHECK(api && clock_api);
    FILE *file=_wfopen(argv[2],L"rb");CHECK(file && !fseek(file,0,SEEK_END));long length=ftell(file);
    CHECK(length>0 && length<16*1024*1024 && !fseek(file,0,SEEK_SET));uint8_t *descriptor=malloc((size_t)length);CHECK(descriptor);
    CHECK(fread(descriptor,1,(size_t)length,file)==(size_t)length && !fclose(file));
    uint64_t hz=_wcstoui64(argv[3],NULL,10);CHECK(hz==12000000 || hz==16000000 || hz==168000000);
    LqCpuCreateInfo info={2,"cortex-m4f",descriptor,(size_t)length};LqCpuHost host={NULL,unexpected_read,unexpected_write};
    CHECK(api->create(&info,&host,&cpu)==0 && api->start(cpu)==0);free(descriptor);
    uint8_t *flash=calloc(1,4096),*ram=calloc(1,128*1024),*saved_ram=malloc(128*1024);CHECK(flash && ram && saved_ram);
    put32(flash,0x2001f000);put32(flash+4,0x101);put32(flash+60,0x201);
    const uint8_t code[]={0,0x20,3,0x49,1,0x30,8,0x60,0xfc,0xe7};memcpy(flash+0x100,code,sizeof(code));put32(flash+0x110,0x20000000);
    const uint8_t handler[]={1,0x36,0x70,0x47};memcpy(flash+0x200,handler,sizeof(handler));
    CHECK(api->map(cpu,0,4096,flash,5)==0 && api->map(cpu,0x20000000,128*1024,ram,7)==0 && api->reset(cpu,LQ_RESET_POWER)==0);
    LqCpuClockState configured;CHECK(clock_api->set_hz(cpu,hz,&configured)==0);
    write32(0xe000e014,127);write32(0xe000e018,0);write32(0xe000e010,7);
    CHECK(api->set_reg(cpu,15,0x101)==0 && cycles()==9 && reg(6)==0);
    LqCpuCheckedRun ready;CHECK(api->run(cpu,0,&ready)==0 && !ready.time_status && !ready.result.instructions);
    /* Settle the zero-count reload boundary before reserving the deadline
     * that actually asserts SysTick. Keep a fractional origin at 12/168 MHz. */
    run(5);CHECK(cycles()==14 && reg(6)==0);
    const uint64_t start=cycles();const LqCpuClockState saved_clock=clock_state();
    uint64_t saved_regs[16];for(unsigned i=0;i<16;++i)saved_regs[i]=reg(i);
    memcpy(saved_ram,ram,128*1024);
    uint64_t accepted=0;
    if(baseline)(void)timer_command("baseline");
    else{
        CHECK(same_clock(timer_command("begin"),saved_clock));
        char count[32];CHECK(GetEnvironmentVariableA("LQEMU_TEST_SYSTICK_MAXIMUM",count,sizeof(count)));
        uint64_t maximum=_strtoui64(count,NULL,10);CHECK(maximum && maximum<4096);
        for(unsigned retry=0;cycles()-start<maximum && retry<32;++retry){LqCpuCheckedRun r;CHECK(api->run(cpu,4096,&r)==0 && r.has_stop && !r.time_status);}
        CHECK(cycles()==start+maximum && reg(6)==0);
        LqCpuCheckedRun blocked;CHECK(api->run(cpu,1,&blocked)==0 && blocked.has_stop && !blocked.time_status && !blocked.result.cycles);
        const LqCpuClockState preview=timer_command("inspect");CHECK(api->request_exit(cpu));
        const LqCpuClockState resolved=timer_command(commit?"commit":"abort");
        if(commit){CHECK(same_clock(resolved,preview));accepted=maximum;}
        else{
            CHECK(same_clock(resolved,saved_clock) && cycles()==start && !memcmp(ram,saved_ram,128*1024));
            for(unsigned i=0;i<16;++i)CHECK(reg(i)==saved_regs[i]);
        }
    }
    execute_units(700-accepted,baseline?1:4096);CHECK(cycles()==start+700 && reg(6)>0);
    const LqCpuClockState final=timer_command("finish");
    /* Include every RAM byte in the comparison via a portable deterministic
     * fold, and print all general registers (the driver also binds sources). */
    uint64_t hash=UINT64_C(14695981039346656037);
    for(size_t i=0;i<128*1024;++i){hash^=ram[i];hash*=UINT64_C(1099511628211);}
    printf("activeSysTickState={\"cycles\":%" PRIu64 ",\"ownPs\":%" PRId64 ",\"phase\":%" PRIu64 ",\"denominator\":%" PRIu64 ",\"ramFold\":\"%016" PRIx64 "\",\"regs\":[",cycles(),final.now_ps,final.phase,final.denominator,hash);
    for(unsigned i=0;i<16;++i)printf("%s%" PRIu64,i?",":"",reg(i));
    puts("]}");
    FILE *ram_file=_wfopen(argv[5],L"wb");CHECK(ram_file && fwrite(ram,1,128*1024,ram_file)==128*1024 && !fclose(ram_file));
    int status;unsigned retry=0;do{status=api->close(&cpu);if(status){CHECK((status==-EBUSY || status==-EAGAIN) && ++retry<1000);Sleep(1);}}while(status);
    free(saved_ram);free(ram);free(flash);return 0;
}
