/* Snapshot time semantics against a real provider, public calls only.
 * Global time below is decoded from the provider-specific v2 wire format;
 * it is not a promise made by the public checked API.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lqemu/cpu_clock.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr,"snapshot-time check %d: %s\n",__LINE__,#c); ExitProcess(1); } } while (0)
static const LqCpuEngineChecked *api;
static const LqCpuClockApi *clock_api;
static LqCpu *cpu;
static uint64_t reg(unsigned index)
{
    uint64_t value=0;unsigned bits=0;
    CHECK(api->get_reg(cpu,index,&value,&bits)==0 && bits==32);return value;
}
static uint64_t cycles(void)
{
    uint64_t value=0;CHECK(api->cycles(cpu,&value)==0);return value;
}
static LqCpuClockState clock_state(void)
{
    LqCpuClockState result;CHECK(clock_api->get(cpu,&result)==0);return result;
}
static int same_clock(LqCpuClockState a,LqCpuClockState b)
{
    return a.now_ps==b.now_ps && a.phase==b.phase && a.denominator==b.denominator &&
        a.period_num==b.period_num && a.frequency_hz==b.frequency_hz;
}
static void run(uint64_t budget)
{
    uint64_t done=0;
    for(unsigned retry=0;done<budget && retry<64;++retry){
        LqCpuCheckedRun result;
        CHECK(api->run(cpu,budget-done,&result)==0 && result.has_stop && !result.time_status);
        CHECK(result.result.instructions==result.result.cycles && result.result.cycles<=budget-done);
        CHECK(result.result.stop==LQ_STOP_BUDGET || result.result.stop==LQ_STOP_EXIT);
        done+=result.result.cycles;
    }
    CHECK(done==budget);
}
static void put32(uint8_t *p,uint32_t value)
{for(unsigned i=0;i<4;++i)p[i]=(uint8_t)(value>>(i*8));}
static uint64_t be64(const uint8_t *p)
{uint64_t value=0;for(unsigned i=0;i<8;++i)value=(value<<8)|p[i];return value;}
static uint8_t *snapshot(size_t *size)
{
    *size=0;CHECK(api->save(cpu,NULL,0,size)==0 && *size>288);
    uint8_t *p=malloc(*size);CHECK(p && api->save(cpu,p,*size,size)==0);
    CHECK(!memcmp(p,"LQARMSS\0",8) && p[8]==0 && p[9]==0 && p[10]==0 && p[11]==2);
    return p;
}
static uint32_t unexpected_read(void *opaque,uint32_t address,unsigned size,uint64_t at,LqMmioResult *out)
{(void)opaque;(void)address;(void)size;(void)at;(void)out;CHECK(0);return 0;}
static void unexpected_write(void *opaque,uint32_t address,uint32_t value,unsigned size,uint64_t at,LqMmioResult *out)
{(void)opaque;(void)address;(void)value;(void)size;(void)at;(void)out;CHECK(0);}

int wmain(int argc,wchar_t **argv)
{
    CHECK(argc==4 || argc==5);
    const int demand_rollback=argc==5 && !wcscmp(argv[4],L"require-rollback");
    CHECK(argc==4 || demand_rollback);
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOOPENFILEERRORBOX);
    HMODULE module=LoadLibraryExW(argv[1],NULL,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);CHECK(module);
    typedef const LqCpuEngineChecked *(*Lookup)(const char *,uint32_t);
    typedef const LqCpuClockApi *(*ClockLookup)(const char *,uint32_t);
    Lookup lookup=(Lookup)(void *)GetProcAddress(module,"lq_cpu_engine_checked");
    ClockLookup clock_lookup=(ClockLookup)(void *)GetProcAddress(module,"lq_cpu_clock_api");CHECK(lookup && clock_lookup);
    api=lookup("tcg-arm",2);clock_api=clock_lookup("tcg-arm",1);CHECK(api && clock_api);
    FILE *file=_wfopen(argv[2],L"rb");CHECK(file && !fseek(file,0,SEEK_END));
    long length=ftell(file);CHECK(length>0 && length<16*1024*1024 && !fseek(file,0,SEEK_SET));
    uint8_t *descriptor=malloc((size_t)length);CHECK(descriptor);
    CHECK(fread(descriptor,1,(size_t)length,file)==(size_t)length && !fclose(file));
    const uint64_t hz=_wcstoui64(argv[3],NULL,10);CHECK(hz==12000000 || hz==16000000 || hz==168000000);
    LqCpuCreateInfo info={2,"cortex-m4f",descriptor,(size_t)length};
    LqCpuHost host={NULL,unexpected_read,unexpected_write};
    CHECK(api->create(&info,&host,&cpu)==0 && api->start(cpu)==0);free(descriptor);
    uint8_t *flash=calloc(1,4096),*ram=calloc(1,128*1024),*saved_ram=malloc(128*1024),*advanced_ram=malloc(128*1024);
    CHECK(flash && ram && saved_ram && advanced_ram);
    put32(flash,0x2001f000);put32(flash+4,0x101);
    const uint8_t code[]={0,0x20,3,0x49,1,0x30,8,0x60,0xfc,0xe7};
    memcpy(flash+0x100,code,sizeof(code));put32(flash+0x110,0x20000000);
    CHECK(api->map(cpu,0,4096,flash,5)==0 && api->map(cpu,0x20000000,128*1024,ram,7)==0);
    CHECK(api->reset(cpu,LQ_RESET_POWER)==0);
    LqCpuClockState configured;CHECK(clock_api->set_hz(cpu,hz,&configured)==0);
    run(336);CHECK(cycles()==336);
    const uint64_t saved_r0=reg(0),saved_pc=reg(15);
    const LqCpuClockState saved_clock=clock_state();size_t size=0;
    uint8_t *saved=snapshot(&size);memcpy(saved_ram,ram,128*1024);
    const uint64_t saved_global=be64(saved+24);
    run(336);CHECK(cycles()==672);
    const uint64_t advanced_r0=reg(0),advanced_pc=reg(15);
    const LqCpuClockState advanced_clock=clock_state();memcpy(advanced_ram,ram,128*1024);
    CHECK(advanced_clock.now_ps>saved_clock.now_ps && advanced_r0>saved_r0);
    /* Invalid input and mismatched board levels must refuse atomically. */
    saved[0]^=1;CHECK(api->load(cpu,saved,size)==-EBADMSG);saved[0]^=1;
    CHECK(cycles()==672 && reg(0)==advanced_r0 && reg(15)==advanced_pc && same_clock(clock_state(),advanced_clock) && !memcmp(ram,advanced_ram,128*1024));
    CHECK(api->set_irq(cpu,0,true)==0 && api->load(cpu,saved,size)==-EXDEV);
    CHECK(cycles()==672 && reg(0)==advanced_r0 && reg(15)==advanced_pc && same_clock(clock_state(),advanced_clock) && !memcmp(ram,advanced_ram,128*1024));
    CHECK(api->set_irq(cpu,0,false)==0);
    CHECK(api->load(cpu,saved,size)==0);
    CHECK(cycles()==336 && reg(0)==saved_r0 && reg(15)==saved_pc);
    CHECK(!memcmp(ram,advanced_ram,128*1024) && memcmp(ram,saved_ram,128*1024));
    const LqCpuClockState loaded_clock=clock_state();
    size_t loaded_size=0;uint8_t *loaded=snapshot(&loaded_size);
    const uint64_t loaded_global=be64(loaded+24);
    CHECK(same_clock(loaded_clock,advanced_clock) && loaded_global>saved_global);
    /* Even restoring all backing RAM cannot make load a time rollback. */
    memcpy(ram,saved_ram,128*1024);CHECK(api->invalidate(cpu,0x20000000,128*1024)==0);
    run(336);CHECK(cycles()==672 && reg(0)==advanced_r0 && reg(15)==advanced_pc && !memcmp(ram,advanced_ram,128*1024));
    const LqCpuClockState replay_clock=clock_state();
    CHECK(replay_clock.now_ps>advanced_clock.now_ps);
    printf("{\"hz\":%" PRIu64 ",\"savedCycles\":336,\"loadedCycles\":336,\"replayedCycles\":672,\"savedOwnPs\":%" PRId64 ",\"advancedOwnPs\":%" PRId64 ",\"loadedOwnPs\":%" PRId64 ",\"replayedOwnPs\":%" PRId64 ",\"savedGlobalNs\":%" PRIu64 ",\"loadedGlobalNs\":%" PRIu64 ",\"registersRestored\":true,\"ramExcluded\":true,\"replayRamEqual\":true,\"invalidRefusals\":2,\"timeRollback\":false}\n",
        hz,saved_clock.now_ps,advanced_clock.now_ps,loaded_clock.now_ps,replay_clock.now_ps,saved_global,loaded_global);
    int status;unsigned retry=0;
    do {status=api->close(&cpu);if(status){CHECK((status==-EBUSY || status==-EAGAIN) && ++retry<1000);Sleep(1);}} while(status);
    free(saved);free(loaded);free(saved_ram);free(advanced_ram);free(ram);free(flash);
    /* Deliberately fail the prospective rollback requirement on this profile. */
    return demand_rollback && !same_clock(loaded_clock,saved_clock)?3:0;
}
