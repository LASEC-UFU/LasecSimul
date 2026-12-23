/* Native API overhead diagnostic, not a silicon or Core throughput benchmark.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <errno.h>
#include <string.h>
#include "lqemu/cpu_checked.h"
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static void put32(uint8_t* p,uint32_t v){for(unsigned n=0;n<4;++n)p[n]=(uint8_t)(v>>(8*n));}
static unsigned unexpected_io;
static int mmio_mode,io_error;
static unsigned io_count;
static uint32_t read_io(void* p,uint32_t a,unsigned s,uint64_t c,LqMmioResult* r){(void)p;
    if(!mmio_mode)++unexpected_io;else{if(a!=0x40000000 || s!=4 || c!=4 || io_count!=1)io_error=1;++io_count;}
    r->exit=true;return 99;}
static void write_io(void* p,uint32_t a,uint32_t v,unsigned s,uint64_t c,LqMmioResult* r){(void)p;
    if(!mmio_mode)++unexpected_io;else{if(a!=0x40000000 || s!=4 || c!=3 || v!=42 || io_count!=0)io_error=1;++io_count;}
    r->exit=true;}
static int retire(const LqCpuEngineChecked* api,LqCpu** cpu){
    int status;ULONGLONG deadline=GetTickCount64()+5000;
    do{status=api->close(cpu);if(!status)break;CHECK(*cpu && (status==-EAGAIN || status==-EBUSY) && GetTickCount64()<deadline);Sleep(1);}while(1);
    CHECK(!*cpu);return 0;
}
int main(int argc,char** argv){
    CHECK(argc==5 || (argc==6 && !strcmp(argv[5],"mmio")));mmio_mode=argc==6;
    unsigned grant=(unsigned)strtoul(argv[3],NULL,10),total=(unsigned)strtoul(argv[4],NULL,10);
    CHECK(grant && grant<=4096 && total && total<=16777216 && total%grant==0 && total%2==0);
    FILE* f=NULL;CHECK(!fopen_s(&f,argv[2],"rb") && f);CHECK(!fseek(f,0,SEEK_END));long length=ftell(f);CHECK(length>0 && length<16777216);rewind(f);
    void* descriptor=malloc((size_t)length);CHECK(descriptor && fread(descriptor,1,(size_t)length,f)==(size_t)length);fclose(f);
    HMODULE dll=LoadLibraryExA(argv[1],NULL,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);CHECK(dll);
    typedef const LqCpuEngineChecked*(*Lookup)(const char*,uint32_t);Lookup lookup=(Lookup)(void*)GetProcAddress(dll,"lq_cpu_engine_checked");CHECK(lookup);
    const LqCpuEngineChecked* api=lookup("tcg-arm",2);CHECK(api);LqCpu* cpu=NULL;LqCpuHost host={NULL,read_io,write_io};LqCpuCreateInfo info={2,"cortex-m4f",descriptor,(size_t)length};
    CHECK(!api->create(&info,&host,&cpu) && !api->start(cpu));
    uint8_t* flash=calloc(1,4096);uint8_t* ram=calloc(1,131072);CHECK(flash && ram);
    put32(flash,0x2001f000);put32(flash+4,0x101);
    /* adds r0,#1; b back. No MMIO, RAM access, WFI, peripherals or IRQ. */
    flash[0x100]=1;flash[0x101]=0x30;flash[0x102]=0xfd;flash[0x103]=0xe7;
    if(mmio_mode){uint8_t code[]={41,0x20,1,0x30,4,0x49,8,0x60,0x0a,0x68,1,0x33,0xfe,0xe7};memcpy(flash+0x100,code,sizeof(code));put32(flash+0x118,0x40000000);}
    CHECK(!api->map(cpu,0,4096,flash,5) && !api->map(cpu,0x20000000,131072,ram,3) && !api->reset(cpu,LQ_RESET_POWER));
    if(mmio_mode){
        CHECK(!api->map(cpu,0x40000000,4,NULL,3));
        CHECK(!api->set_reg(cpu,2,0xaaaa) && !api->set_reg(cpu,3,0));
        unsigned completed=0,calls=0,exits=0,empty=0;
        while(completed<6){unsigned budget=grant<6-completed?grant:6-completed;LqCpuCheckedRun r;
            CHECK(!api->run(cpu,budget,&r) && r.has_stop && !r.time_status && r.result.instructions==r.result.cycles && r.result.cycles<=budget);
            if(!r.result.cycles){CHECK(!completed && !io_count && r.result.stop==LQ_STOP_EXIT && ++empty<16);continue;}
            completed+=(unsigned)r.result.cycles;++calls;
            if(r.result.stop==LQ_STOP_EXIT){uint64_t value=0,pc=0;unsigned bits=0;++exits;
                CHECK(!api->get_reg(cpu,2,&value,&bits) && !api->get_reg(cpu,15,&pc,&bits));
                CHECK(exits==1?(completed==4 && io_count==1 && pc==0x108 && value==0xaaaa):(exits==2 && completed==5 && io_count==2 && pc==0x10a && value==99));
            }else CHECK(r.result.stop==LQ_STOP_BUDGET);
        }
        uint64_t value=0;unsigned bits=0;CHECK(exits==2 && io_count==2 && !io_error && !unexpected_io && !api->get_reg(cpu,3,&value,&bits) && value==1);
        CHECK(!retire(api,&cpu));free(ram);free(flash);free(descriptor);
        printf("mmioGrant={\"passed\":true,\"grant\":%u,\"calls\":%u,\"instructions\":6,\"writeCycle\":3,\"readCycle\":4,\"yieldAfterCommit\":true,\"readConsumedBeforeReturn\":true}\n",grant,calls);return 0;
    }
    unsigned warm=0,attempts=0;
    while(warm<4096){LqCpuCheckedRun r;int status=api->run(cpu,4096-warm>256?256:4096-warm,&r);
        if(status || !r.has_stop || r.time_status || r.result.instructions!=r.result.cycles)fprintf(stderr,"warm status=%d stop=%d has=%d cycles=%llu instructions=%llu time=%d\n",status,r.result.stop,r.has_stop,(unsigned long long)r.result.cycles,(unsigned long long)r.result.instructions,r.time_status);
        CHECK(!status && r.has_stop && !r.time_status && r.result.instructions==r.result.cycles && r.result.cycles<=256 && (r.result.stop==LQ_STOP_BUDGET || r.result.stop==LQ_STOP_EXIT));warm+=(unsigned)r.result.cycles;CHECK(++attempts<128);}
    CHECK(!api->set_reg(cpu,0,0) && !api->set_reg(cpu,15,0x101));uint64_t before=0;CHECK(!api->cycles(cpu,&before));
    DWORD_PTR affinity=SetThreadAffinityMask(GetCurrentThread(),(DWORD_PTR)1<<4);CHECK(affinity);
    LARGE_INTEGER frequency,start,end;CHECK(QueryPerformanceFrequency(&frequency) && QueryPerformanceCounter(&start));
    unsigned completed=0,calls=0;
    while(completed<total){LqCpuCheckedRun r;int status=api->run(cpu,grant,&r);
        CHECK(!status && r.has_stop && !r.time_status && r.result.stop==LQ_STOP_BUDGET && r.result.cycles==grant && r.result.instructions==grant);completed+=grant;++calls;}
    CHECK(QueryPerformanceCounter(&end));CHECK(SetThreadAffinityMask(GetCurrentThread(),affinity));
    uint64_t cycles=0,value=0,pc=0;unsigned bits=0;
    CHECK(!api->cycles(cpu,&cycles) && cycles-before==total);
    CHECK(!api->get_reg(cpu,0,&value,&bits) && bits==32 && value==total/2);
    CHECK(!api->get_reg(cpu,15,&pc,&bits) && pc==0x100);
    CHECK(!unexpected_io);
    const double seconds=(double)(end.QuadPart-start.QuadPart)/(double)frequency.QuadPart;
    CHECK(!retire(api,&cpu));free(ram);free(flash);free(descriptor);
    /* Native ARM runtime is retained by design; process exit retires it. */
    printf("nativeGrant={\"passed\":true,\"grant\":%u,\"instructions\":%u,\"calls\":%u,\"r0\":%llu,\"pc\":%llu,\"seconds\":%.9f,\"nsPerCall\":%.3f,\"nsPerInstruction\":%.3f,\"affinityRestored\":true}\n",grant,total,calls,(unsigned long long)value,(unsigned long long)pc,seconds,seconds*1e9/calls,seconds*1e9/total);return 0;
}
