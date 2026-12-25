/* Public ABI microbenchmark: fixed own ADD/branch loop, no guest MMIO/IRQ.
 * This does not authorize larger grants in the Core circuit.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lqemu/cpu_service.h"

static const LqCpuEngineChecked *api;
static const LqCpuServiceApi *service_api;
static LqCpu *cpu;
static LqCpuService *service;
static unsigned mmio;
static unsigned char flash[4096],ram[4096];
static int failure;
#define REQUIRE(c) do{if(!(c)){fprintf(stderr,"grant check line=%d expression=%s\n",__LINE__,#c);failure=1;goto cleanup;}}while(0)
static uint32_t read_mmio(void *o,uint32_t a,unsigned s,uint64_t c,LqMmioResult *out)
{(void)o;(void)a;(void)s;(void)c;++mmio;out->exit=true;return 0;}
static void write_mmio(void *o,uint32_t a,uint32_t v,unsigned s,uint64_t c,LqMmioResult *out)
{(void)o;(void)a;(void)v;(void)s;(void)c;++mmio;out->exit=true;}
static void put32(unsigned char *p,uint32_t v){for(unsigned i=0;i<4;++i)p[i]=(unsigned char)(v>>(8*i));}
static int reg(unsigned n,uint64_t *v){unsigned bits=0;return api->get_reg(cpu,n,v,&bits) || bits!=32;}
static int execute(uint64_t amount,unsigned grant,uint64_t *calls,uint64_t *shorts)
{
    uint64_t done=0;*calls=*shorts=0;
    while(done<amount) {
        uint64_t budget=amount-done;if(budget>grant)budget=grant;LqCpuCheckedRun r;
        int status=api->run(cpu,budget,&r);++*calls;
        if(status || !r.has_stop || r.time_status || r.result.instructions!=r.result.cycles || r.result.instructions>budget ||
           (*calls>amount*4+1024) || mmio)return 1;
        if(r.result.instructions<budget)++*shorts;
        done+=r.result.instructions;
    }
    return 0;
}
int wmain(int argc,wchar_t **argv)
{
    DWORD_PTR affinity=0;unsigned char *image=NULL;FILE *file=NULL;unsigned rejected=0,windows=0,query_windows=0;
    LARGE_INTEGER frequency;uint64_t n=0;unsigned rounds=0,broken=0;bool shared=false;
    REQUIRE(argc==8);n=_wcstoui64(argv[4],NULL,10);rounds=(unsigned)wcstoul(argv[5],NULL,10);broken=(unsigned)wcstoul(argv[6],NULL,10);
    REQUIRE(n>=65536 && n<=UINT64_C(16777216) && !(n%1024) && rounds>=1 && rounds<=14);
    shared=!wcscmp(argv[3],L"service");REQUIRE(shared || !wcscmp(argv[3],L"exclusive"));
    unsigned pin=(unsigned)wcstoul(argv[7],NULL,10);REQUIRE(pin<sizeof(DWORD_PTR)*8);
    affinity=SetThreadAffinityMask(GetCurrentThread(),(DWORD_PTR)1<<pin);REQUIRE(affinity && QueryPerformanceFrequency(&frequency));
    file=_wfopen(argv[2],L"rb");REQUIRE(file && !fseek(file,0,SEEK_END));long length=ftell(file);REQUIRE(length>0 && !fseek(file,0,SEEK_SET));
    image=malloc((size_t)length);REQUIRE(image && fread(image,1,(size_t)length,file)==(size_t)length);fclose(file);file=NULL;
    HMODULE module=LoadLibraryExW(argv[1],NULL,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);REQUIRE(module);
    LqCpuHost host={NULL,read_mmio,write_mmio};LqCpuCreateInfo info={LQ_CPU_CHECKED_API_VERSION,"cortex-m4f",image,(size_t)length};
    if(shared) {
        typedef const LqCpuServiceApi *(*Lookup)(const char*,uint32_t);
        Lookup lookup=(Lookup)GetProcAddress(module,"lq_cpu_service_api");REQUIRE(lookup);
        service_api=lookup("tcg-arm",LQ_CPU_SERVICE_API_VERSION);REQUIRE(service_api && service_api->cpu && service_api->create && service_api->start && service_api->open && service_api->close);
        api=service_api->cpu;LqCpuServiceInfo request={LQ_CPU_SERVICE_API_VERSION,1,&info};
        REQUIRE(!service_api->create(&request,&service));
        int started=0;unsigned attempts=0;
        do {started=service_api->start(service);if(started==-EAGAIN)Sleep(1);}while(started==-EAGAIN && ++attempts<3000);
        REQUIRE(!started && !service_api->open(service,0,&host,&cpu));
    } else {
        typedef const LqCpuEngineChecked *(*Lookup)(const char*,uint32_t);
        Lookup lookup=(Lookup)GetProcAddress(module,"lq_cpu_engine_checked");REQUIRE(lookup);
        api=lookup("tcg-arm",LQ_CPU_CHECKED_API_VERSION);REQUIRE(api && api->create && !api->create(&info,&host,&cpu));
    }
    REQUIRE(api->run && api->close && api->start && api->reset && api->map && api->get_reg && api->cycles && !api->start(cpu));
    put32(flash,0x20001000);put32(flash+4,0x101);
    /* adds r0,#1; b 0x100. The negative oracle changes the immediate to 2. */
    flash[0x100]=(unsigned char)(broken?2:1);flash[0x101]=0x30;flash[0x102]=0xfd;flash[0x103]=0xe7;
    REQUIRE(!api->map(cpu,0,sizeof(flash),flash,LQ_ACCESS_READ|LQ_ACCESS_EXEC));
    REQUIRE(!api->map(cpu,0x20000000,sizeof(ram),ram,LQ_ACCESS_READ|LQ_ACCESS_WRITE));
    const unsigned grants[]={1,2,4,16,64,256,1024};
    for(unsigned round=0;round<rounds;++round) {
      for(unsigned at=0;at<7;++at) {
        unsigned index=((round&1)?6-at:at)+round;index%=7;unsigned grant=grants[index];
        REQUIRE(!api->reset(cpu,LQ_RESET_POWER));uint64_t r0=0,pc=0,cycles=0;
        REQUIRE(!reg(0,&r0) && !reg(15,&pc) && r0==0 && pc==0x100 && !api->cycles(cpu,&cycles) && !cycles);
        LqCpuCheckedRun zero;REQUIRE(!api->run(cpu,0,&zero) && zero.has_stop && !zero.time_status && !zero.result.instructions && !zero.result.cycles);
        uint64_t calls=0,shorts=0;REQUIRE(!execute(65536,grant,&calls,&shorts) && !reg(0,&r0) && !reg(15,&pc));
        if(r0!=32768 || pc!=0x100) {rejected=1;failure=65;goto cleanup;}
        REQUIRE(!api->cycles(cpu,&cycles) && cycles==65536);
        LARGE_INTEGER begin,end;REQUIRE(QueryPerformanceCounter(&begin));
        int status=execute(n,grant,&calls,&shorts);REQUIRE(QueryPerformanceCounter(&end));
        REQUIRE(!status && !reg(0,&r0) && !reg(15,&pc) && !api->cycles(cpu,&cycles));
        REQUIRE(r0==(n+65536)/2 && pc==0x100 && cycles==n+65536 && !mmio && end.QuadPart>begin.QuadPart);
        double seconds=(double)(end.QuadPart-begin.QuadPart)/frequency.QuadPart;
        printf("nativeGrantBench={\"round\":%u,\"grant\":%u,\"instructions\":%" PRIu64 ",\"calls\":%" PRIu64 ",\"shortCalls\":%" PRIu64 ",\"seconds\":%.9f,\"r0\":%" PRIu64 ",\"pc\":%" PRIu64 ",\"cycles\":%" PRIu64 ",\"mmio\":0}\n",round,grant,n,calls,shorts,seconds,r0,pc,cycles);fflush(stdout);++windows;
      }
      uint64_t before=0,after=0,r0=0,pc=0;REQUIRE(!api->cycles(cpu,&before));
      for(unsigned i=0;i<65536;++i)REQUIRE(!api->cycles(cpu,&after) && after==before);
      LARGE_INTEGER begin,end;REQUIRE(QueryPerformanceCounter(&begin));
      for(uint64_t i=0;i<n;++i)REQUIRE(!api->cycles(cpu,&after) && after==before);
      REQUIRE(QueryPerformanceCounter(&end) && !reg(0,&r0) && !reg(15,&pc));
      REQUIRE(r0==(n+65536)/2 && pc==0x100 && after==before && !mmio && end.QuadPart>begin.QuadPart);
      printf("nativeQueryBench={\"round\":%u,\"calls\":%" PRIu64 ",\"seconds\":%.9f,\"before\":%" PRIu64 ",\"after\":%" PRIu64 ",\"guestInstructions\":0}\n",round,n,(double)(end.QuadPart-begin.QuadPart)/frequency.QuadPart,before,after);fflush(stdout);++query_windows;
    }
cleanup:
    if(file)fclose(file);free(image);
    if(cpu && api && api->close) {
        int status=0;unsigned attempts=0;
        do {status=api->close(&cpu);if(status)Sleep(1);}while((status==-EAGAIN || status==-EBUSY) && ++attempts<3000);
        if(status || cpu)failure=2;
    }
    if(service && service_api && service_api->close) {
        int status=0;unsigned attempts=0;
        do {status=service_api->close(&service);if(status)Sleep(1);}while((status==-EAGAIN || status==-EBUSY) && ++attempts<3000);
        if(status || service)failure=3;
    }
    bool restored=!affinity || SetThreadAffinityMask(GetCurrentThread(),affinity)!=0;if(!restored)failure=4;
    printf("nativeGrantSummary={\"passed\":%s,\"oracleRejected\":%u,\"windows\":%u,\"queryWindows\":%u,\"handlesCleared\":%s,\"affinityRestored\":%s}\n",failure?"false":"true",rejected,windows,query_windows,(!cpu && !service)?"true":"false",restored?"true":"false");
    /* Native module remains pinned: unload is a separate lifecycle gate. */
    return failure;
}
