/* Reuse the public-call fixture helpers, not its main or test results.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#define wmain snapshot_time_fixture_unused_main
#include "cpu_checked_snapshot_time_client.c"
#undef wmain

static LqCpuClockState command(const char *name)
{
    CHECK(SetEnvironmentVariableA("LQEMU_TEST_CLOCK_RESERVATION",name));
    return clock_state();
}

int wmain(int argc,wchar_t **argv)
{
    CHECK(argc==4);SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOOPENFILEERRORBOX);
    HMODULE module=LoadLibraryExW(argv[1],NULL,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);CHECK(module);
    typedef const LqCpuEngineChecked *(*Lookup)(const char *,uint32_t);
    typedef const LqCpuClockApi *(*ClockLookup)(const char *,uint32_t);
    Lookup lookup=(Lookup)(void *)GetProcAddress(module,"lq_cpu_engine_checked");
    ClockLookup clock_lookup=(ClockLookup)(void *)GetProcAddress(module,"lq_cpu_clock_api");CHECK(lookup && clock_lookup);
    api=lookup("tcg-arm",2);clock_api=clock_lookup("tcg-arm",1);CHECK(api && clock_api);
    FILE *file=_wfopen(argv[2],L"rb");CHECK(file && !fseek(file,0,SEEK_END));long length=ftell(file);
    CHECK(length>0 && length<16*1024*1024 && !fseek(file,0,SEEK_SET));uint8_t *descriptor=malloc((size_t)length);CHECK(descriptor);
    CHECK(fread(descriptor,1,(size_t)length,file)==(size_t)length && !fclose(file));
    const uint64_t hz=_wcstoui64(argv[3],NULL,10);CHECK(hz==12000000 || hz==16000000 || hz==168000000);
    LqCpuCreateInfo info={2,"cortex-m4f",descriptor,(size_t)length};LqCpuHost host={NULL,unexpected_read,unexpected_write};
    CHECK(api->create(&info,&host,&cpu)==0 && api->start(cpu)==0);free(descriptor);
    uint8_t *flash=calloc(1,4096),*ram=calloc(1,128*1024),*saved_ram=malloc(128*1024),*advanced_ram=malloc(128*1024);
    CHECK(flash && ram && saved_ram && advanced_ram);put32(flash,0x2001f000);put32(flash+4,0x101);
    const uint8_t code[]={0,0x20,3,0x49,1,0x30,8,0x60,0xfc,0xe7};
    memcpy(flash+0x100,code,sizeof(code));put32(flash+0x110,0x20000000);
    CHECK(api->map(cpu,0,4096,flash,5)==0 && api->map(cpu,0x20000000,128*1024,ram,7)==0 && api->reset(cpu,LQ_RESET_POWER)==0);
    LqCpuClockState configured;CHECK(clock_api->set_hz(cpu,hz,&configured)==0);
    run(337);CHECK(cycles()==337);
    const uint64_t saved_r0=reg(0),saved_pc=reg(15);const LqCpuClockState saved_clock=clock_state();
    size_t size=0;uint8_t *saved=snapshot(&size);memcpy(saved_ram,ram,128*1024);
    CHECK(same_clock(command("begin"),saved_clock));run(337);CHECK(cycles()==674);
    const uint64_t advanced_r0=reg(0),advanced_pc=reg(15);memcpy(advanced_ram,ram,128*1024);
    const LqCpuClockState advanced_clock=command("inspect");CHECK(advanced_clock.now_ps>saved_clock.now_ps);
    CHECK(api->request_exit(cpu));
    CHECK(same_clock(command("abort"),saved_clock));
    /* The clock reservation alone deliberately leaves CPU/RAM/counters intact. */
    CHECK(cycles()==674 && reg(0)==advanced_r0 && reg(15)==advanced_pc && !memcmp(ram,advanced_ram,128*1024));
    CHECK(api->load(cpu,saved,size)==0 && cycles()==337 && reg(0)==saved_r0 && reg(15)==saved_pc);
    memcpy(ram,saved_ram,128*1024);CHECK(api->invalidate(cpu,0x20000000,128*1024)==0);
    run(337);CHECK(cycles()==674 && reg(0)==advanced_r0 && reg(15)==advanced_pc && !memcmp(ram,advanced_ram,128*1024));
    CHECK(same_clock(clock_state(),advanced_clock));
    CHECK(same_clock(command("begin"),advanced_clock));run(337);CHECK(cycles()==1011);
    const LqCpuClockState final_clock=command("inspect");CHECK(api->request_exit(cpu));
    CHECK(same_clock(command("commit"),final_clock));
    CHECK(same_clock(clock_state(),final_clock));
    puts("clockReservationClient={\"clockAbort\":true,\"cpuRamReplayEqual\":true,\"fractionPreserved\":true,\"commit\":true,\"virtualCycles\":1011,\"executedInstructions\":1348}");
    int status;unsigned retry=0;
    do{status=api->close(&cpu);if(status){CHECK((status==-EBUSY || status==-EAGAIN) && ++retry<1000);Sleep(1);}}while(status);
    free(saved);free(saved_ram);free(advanced_ram);free(ram);free(flash);return 0;
}
