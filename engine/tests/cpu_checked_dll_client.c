/* Standalone MSVC client of the checked provider DLL, public headers only.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lqemu/cpu_checked.h"
#include "lqemu/cpu_idle.h"

static LONG checks;
#define CHECK(c) do { if(!(c)){fprintf(stderr,"DLL client check %d: %s\n",__LINE__,#c);ExitProcess(1);} InterlockedIncrement(&checks); } while(0)
static const LqCpuEngineChecked *api;
static const LqCpuIdleApi *idle_api;
static unsigned idle_queries;
static LqCpu *cpu;
static uint64_t guest;
static unsigned reads,writes;

static uint32_t read_mmio(void *opaque,uint32_t address,unsigned size,uint64_t cycle,LqMmioResult *out)
{
    (void)opaque;(void)out;
    CHECK(address==0x40000000 && size==4 && cycle==7);++reads;return 99;
}
static void write_mmio(void *opaque,uint32_t address,uint32_t value,unsigned size,uint64_t cycle,LqMmioResult *out)
{
    (void)opaque;(void)out;
    CHECK(address==0x40000000 && size==4 && cycle==6 && value==42);++writes;
    uint64_t unchanged=123;CHECK(api->cycles(cpu,&unchanged)<0 && unchanged==123);
    if(idle_api){LqCpuIdleState state,copy;memset(&state,0xa5,sizeof(state));memcpy(&copy,&state,sizeof(copy));
        CHECK(idle_api->query(cpu,&state)<0 && !memcmp(&state,&copy,sizeof(state)));}
}
static uint64_t reg_value(unsigned reg)
{
    uint64_t value=0;unsigned bits=0;CHECK(api->get_reg(cpu,reg,&value,&bits)==0 && bits==32);return value;
}
static uint64_t cycles(void)
{
    uint64_t value=0;CHECK(api->cycles(cpu,&value)==0);return value;
}
static bool idle_query(LqCpuIdleState *state)
{
    if(!idle_api)return false;
    LqCpuIdleState copy;memset(state,0xa5,sizeof(*state));memcpy(&copy,state,sizeof(copy));const uint64_t before=cycles(),pc=reg_value(15),r5=reg_value(5);
    const int status=idle_api->query(cpu,state);++idle_queries;
    if(status==-ENOTSUP){CHECK(!memcmp(state,&copy,sizeof(copy)) && cycles()==before && reg_value(15)==pc && reg_value(5)==r5);return false;}
    CHECK(status==0 && cycles()==before && state->own.denominator && state->own.phase<state->own.denominator);
    LqCpuIdleState again;CHECK(idle_api->query(cpu,&again)==0 && cycles()==before);
    CHECK(again.own.now_ps==state->own.now_ps && again.own.phase==state->own.phase && again.deadline_ps==state->deadline_ps && again.sleeping==state->sleeping);
    CHECK(reg_value(15)==pc && reg_value(5)==r5);
    return true;
}
static void run_to(unsigned count,LqStop stop,unsigned budget)
{
    unsigned completed=0;
    for(unsigned attempts=0;attempts<32;++attempts) {
        LqCpuCheckedRun answer;
        CHECK(api->run(cpu,budget-completed,&answer)==0 && answer.has_stop && !answer.time_status);
        CHECK(answer.result.instructions==answer.result.cycles);
        completed+=(unsigned)answer.result.instructions;guest+=answer.result.instructions;
        CHECK(completed<=count);
        if(answer.result.stop==stop){CHECK(completed==count);return;}
        CHECK(answer.result.stop==LQ_STOP_EXIT);
    }
    CHECK(0);
}
static void put32(uint8_t *buffer,uint32_t value)
{for(unsigned n=0;n<4;++n)buffer[n]=(uint8_t)(value>>(n*8));}
static uint32_t get32(const uint8_t *buffer)
{return (uint32_t)buffer[0]|(uint32_t)buffer[1]<<8|(uint32_t)buffer[2]<<16|(uint32_t)buffer[3]<<24;}
static void write32(uint32_t address,uint32_t value)
{
    uint8_t code[]={1,0x48,2,0x49,8,0x60,0xfe,0xe7},data[8];put32(data,value);put32(data+4,address);
    CHECK(api->debug_access(cpu,0x600,code,sizeof(code),true)==0);
    CHECK(api->debug_access(cpu,0x608,data,sizeof(data),true)==0);
    CHECK(api->set_reg(cpu,15,0x601)==0);run_to(3,LQ_STOP_BUDGET,3);
}
static DWORD WINAPI foreign(void *unused)
{
    (void)unused;uint64_t value=123;unsigned bits=777;
    CHECK(api->get_reg(cpu,0,&value,&bits)==-EPERM && value==123 && bits==777);
    if(idle_api){LqCpuIdleState state,copy;memset(&state,0xa5,sizeof(state));memcpy(&copy,&state,sizeof(copy));
        CHECK(idle_api->query(cpu,&state)==-EPERM && !memcmp(&state,&copy,sizeof(state)));}
    return api->request_exit(cpu)?1:0;
}
static uint8_t *read_image(const wchar_t *path,size_t *length)
{
    FILE *file=NULL;CHECK(_wfopen_s(&file,path,L"rb")==0 && file);
    CHECK(fseek(file,0,SEEK_END)==0);long bytes=ftell(file);CHECK(bytes>0 && bytes<16*1024*1024);
    CHECK(fseek(file,0,SEEK_SET)==0);uint8_t *data=malloc((size_t)bytes);CHECK(data);
    CHECK(fread(data,1,(size_t)bytes,file)==(size_t)bytes);CHECK(fclose(file)==0);*length=(size_t)bytes;return data;
}
int wmain(int argc,wchar_t **argv)
{
    CHECK(argc==3 || (argc==4 && !wcscmp(argv[3],L"reject")));
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOOPENFILEERRORBOX);
    bool was_fiber=IsThreadAFiber()!=0;
    const char *host_policy=getenv("LASECSIMUL_LQEMU_DRAIN_THROUGH_IO");
    char *original_policy=host_policy?_strdup(host_policy):NULL;
    CHECK(!host_policy || original_policy);
    HMODULE module=LoadLibraryExW(argv[1],NULL,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if(!module){fprintf(stderr,"DLL load failed: %lu\n",GetLastError());return 2;}
    typedef const LqCpuEngineChecked *(*Lookup)(const char *,uint32_t);
    Lookup lookup=(Lookup)(void *)GetProcAddress(module,"lq_cpu_engine_checked");CHECK(lookup);
    CHECK(!lookup("tcg-arm",1) && !lookup("missing",2) && !lookup(NULL,2));
    api=lookup("tcg-arm",2);CHECK(api && api->api_version==2 && api->exclusive_native_runtime && !api->cycles_per_instruction_exact);
    typedef const LqCpuIdleApi *(*IdleLookup)(const char *,uint32_t);
    IdleLookup idle_lookup=(IdleLookup)(void *)GetProcAddress(module,"lq_cpu_idle_api");
    if(idle_lookup){CHECK(!idle_lookup(NULL,1) && !idle_lookup("tcg-arm-service",1) && !idle_lookup("tcg-arm",99));
        idle_api=idle_lookup("tcg-arm",1);CHECK(idle_api && idle_api->api_version==1 && idle_api->struct_size>=sizeof(*idle_api) && idle_api->query);
        LqCpuIdleState state,copy;memset(&state,0xa5,sizeof(state));memcpy(&copy,&state,sizeof(copy));
        CHECK(idle_api->query(NULL,&state)==-EINVAL && !memcmp(&state,&copy,sizeof(state)));}
    CHECK(api->create && api->start && api->close && api->reset && api->map && api->run && api->request_exit &&
          api->set_irq && api->cycles && api->get_reg && api->set_reg && api->debug_access && api->breakpoint &&
          api->watchpoint && api->invalidate && api->save && api->load && api->idle);
    size_t image_size;uint8_t *image=read_image(argv[2],&image_size);
    LqCpuHost host={NULL,read_mmio,write_mmio};LqCpuCreateInfo info={2,"cortex-m4f",image,image_size};
    cpu=(void *)(uintptr_t)1;info.api_version=1;
    CHECK(api->create(&info,&host,&cpu)==-EINVAL && cpu==(void *)(uintptr_t)1);info.api_version=2;
    if(argc==4) {
        CHECK(api->create(&info,&host,&cpu)==-EBADMSG && cpu==(void *)(uintptr_t)1);
        free(image);free(original_policy);
        puts("Checked DLL rejected descriptor: preserved=1 guest=0");return 0;
    }
    CHECK(api->create(&info,&host,&cpu)==0 && !api->request_exit(cpu));CHECK(api->close(&cpu)==0 && !cpu);
    CHECK(api->create(&info,&host,&cpu)==0);memset(image,0,image_size);free(image);
    CHECK(api->start(cpu)==0 && api->start(cpu)==-EALREADY);
    uint8_t *flash=calloc(1,4096),*ram=calloc(1,128*1024);CHECK(flash && ram);
    put32(flash,0x2001f000);put32(flash+4,0x101);put32(flash+60,0x201);put32(flash+64,0x201);
    uint8_t main_code[]={41,0x20,1,0x30,4,0x49,8,0x60,0x0a,0x68,0x30,0xbf,1,0x34,0xfe,0xe7};
    uint8_t handler[]={1,0x35,0x70,0x47};memcpy(flash+0x100,main_code,sizeof(main_code));
    memcpy(flash+0x200,handler,sizeof(handler));put32(flash+0x118,0x40000000);
    CHECK(api->map(cpu,0,4096,flash,5)==0 && api->map(cpu,0x20000000,128*1024,ram,7)==0 && api->map(cpu,0x40000000,4,NULL,3)==0);
    CHECK(api->reset(cpu,LQ_RESET_POWER)==0);
    LqCpuIdleState planned;if(idle_query(&planned))CHECK(!planned.sleeping && planned.own.now_ps==0);
    if(idle_api)CHECK(idle_api->query(cpu,NULL)==-EINVAL);
    HANDLE thread=CreateThread(NULL,0,foreign,NULL,0,NULL);CHECK(thread);
    CHECK(WaitForSingleObject(thread,5000)==WAIT_OBJECT_0);DWORD result=0;CHECK(GetExitCodeThread(thread,&result) && result==1);CloseHandle(thread);
    run_to(0,LQ_STOP_EXIT,0);write32(0xe000e100,1);CHECK(api->set_reg(cpu,15,0x101)==0);
    run_to(6,LQ_STOP_SLEEP,6);CHECK(reads==1 && writes==1);
    CHECK(api->set_irq(cpu,0,true)==0 && api->set_irq(cpu,0,false)==0);run_to(3,LQ_STOP_BUDGET,3);CHECK(reg_value(5)==1 && cycles()==12);
    size_t needed=0;CHECK(api->save(cpu,NULL,0,&needed)==0 && needed>288);uint8_t *saved=malloc(needed);CHECK(saved);
    CHECK(api->save(cpu,saved,needed,&needed)==0 && api->set_reg(cpu,0,0xaa)==0);ram[0]=0xa5;
    saved[0]^=1;CHECK(api->load(cpu,saved,needed)==-EBADMSG && reg_value(0)==0xaa);saved[0]^=1;
    CHECK(api->load(cpu,saved,needed)==0 && reg_value(0)==42 && ram[0]==0xa5);free(saved);
    uint32_t pc=(uint32_t)reg_value(15);CHECK(api->breakpoint(cpu,pc,true)==0);run_to(0,LQ_STOP_BREAKPOINT,8);CHECK(api->breakpoint(cpu,pc,false)==0);
    uint8_t code[]={7,0x20,3,0x49,8,0x60,0,0xbf,0x30,0xbf},literal[4];put32(literal,0x20000004);
    CHECK(api->debug_access(cpu,0x400,code,sizeof(code),true)==0 && api->debug_access(cpu,0x410,literal,4,true)==0);
    CHECK(api->set_reg(cpu,15,0x401)==0 && api->watchpoint(cpu,0x20000004,4,2,true)==0);
    run_to(2,LQ_STOP_WATCHPOINT,32);CHECK(!get32(ram+4));CHECK(api->watchpoint(cpu,0x20000004,4,2,false)==0);
    run_to(1,LQ_STOP_BUDGET,1);CHECK(get32(ram+4)==7);CHECK(api->set_reg(cpu,15,0x401)==0);run_to(2,LQ_STOP_BUDGET,2);
    CHECK(api->set_reg(cpu,15,0x401)==0);flash[0x400]=9;CHECK(api->invalidate(cpu,0x400,2)==0);
    run_to(2,LQ_STOP_BUDGET,2);CHECK(reg_value(0)==9);run_to(1,LQ_STOP_BUDGET,1);run_to(2,LQ_STOP_SLEEP,2);CHECK(guest==22 && get32(ram+4)==9);
    uint64_t before=cycles();LqCpuIdleResult idle;
    CHECK(api->idle(cpu,2,&idle)==0 && idle.cycles==2 && !idle.wakeup && cycles()==before+2);
    CHECK(api->reset(cpu,LQ_RESET_SYSTEM)==0);write32(0xe000e014,15);write32(0xe000e018,0);write32(0xe000e010,7);
    uint8_t wfi[]={0x30,0xbf};CHECK(api->debug_access(cpu,0x700,wfi,2,true)==0 && api->set_reg(cpu,15,0x701)==0);run_to(1,LQ_STOP_SLEEP,1);
    if(idle_query(&planned))CHECK(planned.sleeping && planned.deadline_ps!=INT64_MAX && planned.deadline_ps>planned.own.now_ps && planned.deadline_ps%1000==0);
    LqCpuIdleResult stopped={123,true};CHECK(api->request_exit(cpu));CHECK(api->idle(cpu,64,&stopped)==-EAGAIN && stopped.cycles==123 && stopped.wakeup);
    run_to(0,LQ_STOP_EXIT,0);before=cycles();CHECK(api->idle(cpu,64,&idle)==0 && idle.cycles && idle.cycles<=64 && idle.wakeup);
    CHECK(cycles()==before+idle.cycles);run_to(3,LQ_STOP_BUDGET,3);CHECK(reg_value(5)==1);write32(0xe000e010,0);
    CHECK(api->reset(cpu,LQ_RESET_POWER)==0 && cycles()==0 && ram[0]==0xa5);run_to(1,LQ_STOP_BUDGET,1);CHECK(guest==39);
    int status;
    ULONGLONG deadline=GetTickCount64()+5000;
    do {status=api->close(&cpu);if(!status)break;CHECK(cpu && (status==-EAGAIN || status==-EBUSY));CHECK(GetTickCount64()<deadline);Sleep(1);} while(1);
    CHECK(!cpu && api->close(&cpu)==0 && (IsThreadAFiber()!=0)==was_fiber);
    CHECK(ram[0]==0xa5 && flash[0x100]==41);free(ram);free(flash);
    host_policy=getenv("LASECSIMUL_LQEMU_DRAIN_THROUGH_IO");
    CHECK(original_policy?(host_policy && !strcmp(host_policy,original_policy)):!host_policy);free(original_policy);
    printf("Idle query client: capability=%u queries=%u readonly=1 foreign=refused reentry=refused outputs=preserved\n",idle_api!=NULL,idle_queries);
    printf("Checked DLL client complete: checks=%ld guest=39 mmio=2 systick=1 idle=bounded snapshot=1 handleCleared=1 abi=%zu/%zu/%zu\n",checks,sizeof(LqCpuCreateInfo),sizeof(LqCpuCheckedRun),sizeof(LqCpuEngineChecked));
    /* QEMU/GLib global-root unload is not established. Keep the module loaded
     * for process lifetime, as required by this experimental profile. */
    return 0;
}
