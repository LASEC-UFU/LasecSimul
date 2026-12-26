/* Aggregate checkpoint native fixture. SPDX-License-Identifier: GPL-3.0-or-later */
#define wmain snapshot_time_fixture_unused_main
#include "cpu_checked_snapshot_time_client.c"
#undef wmain
static LqCpuClockState cp_command(const char *name)
{CHECK(SetEnvironmentVariableA("LQEMU_TEST_ARM_CHECKPOINT",name));return clock_state();}
static unsigned callback_writes;
static void count_write(void *opaque,uint32_t address,uint32_t value,unsigned size,uint64_t at,LqMmioResult *out)
{(void)opaque;(void)address;(void)value;(void)size;(void)at;(void)out;++callback_writes;}
static void guard_checks(uint8_t *ram)
{
    uint64_t before=cycles(),pc=reg(15);uint8_t sample[16];memcpy(sample,ram,16);
    LqCpu *copy=cpu;size_t needed=123;
    CHECK(api->close(&copy)==-EBUSY && copy==cpu && api->reset(cpu,LQ_RESET_POWER)==-EBUSY);
    CHECK(api->set_reg(cpu,0,12)==-EBUSY && api->set_irq(cpu,0,true)==-EBUSY);
    CHECK(api->map(cpu,0x30000000,4,ram,3)==-EBUSY && api->debug_access(cpu,0x20000000,sample,16,true)==-EBUSY);
    CHECK(api->save(cpu,NULL,0,&needed)==-EBUSY && needed==123 && api->load(cpu,sample,16)==-EBUSY);
    CHECK(api->invalidate(cpu,0x20000000,16)==-EBUSY && api->breakpoint(cpu,(uint32_t)pc,true)==-EBUSY);
    LqCpuClockState state,old;memset(&state,0xa5,sizeof(state));memcpy(&old,&state,sizeof(old));
    CHECK(clock_api->set_hz(cpu,24000000,&state)==-EBUSY && !memcmp(&old,&state,sizeof(old)));
    CHECK(cycles()==before && reg(15)==pc && !memcmp(sample,ram,16));
}
int wmain(int argc,wchar_t **argv)
{
    CHECK(argc==5);SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOOPENFILEERRORBOX);
    const int code_probe=!wcscmp(argv[4],L"code"),mmio=!wcscmp(argv[4],L"native-mmio") || !wcscmp(argv[4],L"host-mmio");
    CHECK(code_probe || mmio || !wcscmp(argv[4],L"replay"));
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
    LqCpuCreateInfo info={2,"cortex-m4f",descriptor,(size_t)length};LqCpuHost host={NULL,unexpected_read,count_write};
    CHECK(api->create(&info,&host,&cpu)==0 && api->start(cpu)==0);free(descriptor);
    uint8_t *flash=calloc(1,4096),*ram=calloc(1,128*1024),*saved_ram=malloc(128*1024),*advanced_ram=malloc(128*1024);
    CHECK(flash && ram && saved_ram && advanced_ram);put32(flash,0x2001f000);put32(flash+4,0x101);
    const uint8_t main_code[]={0,0x20,9,0x49,9,0x4a,10,0x4b,0x14,0x46,1,0x34,1,0x30,8,0x60,150,0x28,0xfb,0xd1,0x13,0x60,0xa0,0x47,0xf8,0xe7};
    memcpy(flash+0x100,main_code,sizeof(main_code));
    put32(flash+0x128,0x20000000);put32(flash+0x12c,0x20000400);put32(flash+0x130,0x47702507);
    ram[0x400]=5;ram[0x401]=0x25;ram[0x402]=0x70;ram[0x403]=0x47;
    if(mmio){
        const uint8_t io_code[]={2,0x49,7,0x20,8,0x60,99,0x22,0xfe,0xe7};memcpy(flash+0x100,io_code,sizeof(io_code));
        put32(flash+0x10c,!wcscmp(argv[4],L"native-mmio")?0xe000e010:0x40000000);
    }
    CHECK(api->map(cpu,0,4096,flash,5)==0 && api->map(cpu,0x20000000,128*1024,ram,7)==0);
    CHECK(api->map(cpu,0x21000000,128*1024,ram,7)==0 && api->map(cpu,0x40000000,4,NULL,3)==0);
    CHECK(api->reset(cpu,LQ_RESET_POWER)==0);LqCpuClockState configured;CHECK(clock_api->set_hz(cpu,hz,&configured)==0);
    /* Settle the native mapping/reset worklist before checkpointing. This
     * calls the ordinary prepare/process path with zero guest allowance. */
    LqCpuCheckedRun prepared;
    CHECK(api->run(cpu,0,&prepared)==0 && prepared.has_stop && !prepared.time_status &&
        !prepared.result.cycles && !prepared.result.instructions && cycles()==0);
    if(!mmio){
        CHECK(api->set_reg(cpu,14,0x101)==0 && api->set_reg(cpu,15,0x20000401)==0);run(2);CHECK(reg(5)==5);
        run(335);
    }
    uint64_t saved_regs[16],advanced_regs[16];for(unsigned i=0;i<16;++i)saved_regs[i]=reg(i);
    const uint64_t saved_cycles=cycles();const LqCpuClockState saved_clock=clock_state();memcpy(saved_ram,ram,128*1024);
    CHECK(same_clock(cp_command("begin"),saved_clock));guard_checks(ram);
    if(mmio){
        for(unsigned retry=0;cycles()<2 && retry<32;++retry){LqCpuCheckedRun result;CHECK(api->run(cpu,10,&result)==0 && result.has_stop && !result.time_status);}
        CHECK(cycles()==2 && reg(15)==0x104 && reg(2)==0 && !callback_writes);
        (void)cp_command("blocked-commit");
    }else{
        run(337);CHECK(reg(5)==7);
        for(unsigned i=0;i<16;++i)advanced_regs[i]=reg(i);
        memcpy(advanced_ram,ram,128*1024);
        (void)cp_command("inspect");
    }
    CHECK(api->request_exit(cpu));CHECK(same_clock(cp_command("abort"),saved_clock));
    CHECK(cycles()==saved_cycles && !memcmp(ram,saved_ram,128*1024));
    for(unsigned i=0;i<16;++i)CHECK(reg(i)==saved_regs[i]);
    if(!mmio && code_probe){
        /* A one-instruction allowance forces a fresh short TB and can hide
         * a stale multi-instruction translation. Match the ordinary path. */
        CHECK(api->set_reg(cpu,15,0x20000401)==0);run(16);CHECK(reg(5)==5);
        CHECK(api->set_reg(cpu,15,0x21000401)==0);run(16);CHECK(reg(5)==5);
    }else if(!mmio){
        run(337);CHECK(cycles()==saved_cycles+337 && !memcmp(ram,advanced_ram,128*1024));
        for(unsigned i=0;i<16;++i)CHECK(reg(i)==advanced_regs[i]);
        const LqCpuClockState replay=clock_state();CHECK(same_clock(cp_command("begin"),replay));run(337);
        const LqCpuClockState final=cp_command("inspect");CHECK(api->request_exit(cpu));
        CHECK(same_clock(cp_command("commit"),final) && same_clock(clock_state(),final));
    }
    printf("armCheckpointClient={\"scenario\":\"%ls\",\"fullRamRestored\":true,\"registersRestored\":16,\"hostWrites\":%u,\"guards\":11}\n",argv[4],callback_writes);
    int status;unsigned retry=0;
    do{status=api->close(&cpu);if(status){CHECK((status==-EBUSY || status==-EAGAIN) && ++retry<1000);Sleep(1);}}while(status);
    free(saved_ram);free(advanced_ram);free(ram);free(flash);return 0;
}
