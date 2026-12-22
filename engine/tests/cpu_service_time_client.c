/* Fractional native service clock oracle, using only public capabilities.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <windows.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lqemu/cpu_service_time.h"
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
typedef const LqCpuServiceApi *(*Lookup)(const char *,uint32_t);
typedef const LqCpuServiceTimeApi *(*TimeLookup)(const char *,uint32_t);
static uint32_t read_host(void *opaque,uint32_t address,unsigned size,uint64_t cycle,LqMmioResult *out){return 0;}
static void write_host(void *opaque,uint32_t address,uint32_t value,unsigned size,uint64_t cycle,LqMmioResult *out){}
static int one(const LqCpuEngineChecked *api,LqCpu *cpu)
{
    for(unsigned n=0;n<16;++n) {
        LqCpuCheckedRun run={0};int status=api->run(cpu,1,&run);
        if(status || !run.has_stop || run.time_status)return 1;
        if(run.result.cycles==1 && run.result.instructions==1)return 0;
        if(run.result.cycles || run.result.instructions || run.result.stop!=LQ_STOP_EXIT)return 1;
    }
    return 1;
}
int wmain(int argc,wchar_t **argv)
{
    CHECK(argc==3);FILE *file=_wfopen(argv[2],L"rb");CHECK(file && !fseek(file,0,SEEK_END));long length=ftell(file);CHECK(length>0);rewind(file);
    void *image=malloc((size_t)length);CHECK(image && fread(image,1,(size_t)length,file)==(size_t)length);fclose(file);
    HMODULE module=LoadLibraryExW(argv[1],NULL,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);CHECK(module);
    Lookup lookup=(Lookup)(void *)GetProcAddress(module,"lq_cpu_service_api");TimeLookup timeLookup=(TimeLookup)(void *)GetProcAddress(module,"lq_cpu_service_time_api");CHECK(lookup && timeLookup);
    const LqCpuServiceApi *api=lookup("tcg-arm",1);const LqCpuServiceTimeApi *timeApi=timeLookup("tcg-arm",1);CHECK(api && timeApi);
    LqCpuCreateInfo cores[2]={{2,"cortex-m4f",image,(size_t)length},{2,"cortex-m4f",image,(size_t)length}};LqCpuServiceInfo info={1,2,cores};LqCpuService *service=NULL;
    CHECK(!api->create(&info,&service));ULONGLONG end=GetTickCount64()+8000;int status;
    while((status=api->start(service))==-EAGAIN){CHECK(GetTickCount64()<end);Sleep(1);}CHECK(!status);
    LqCpuHost host={NULL,read_host,write_host};LqCpu *cpu[2]={0};unsigned char rom[2][4096]={{0}};
    for(unsigned i=0;i<2;++i) {
        rom[i][1]=0x10;rom[i][3]=0x20;rom[i][4]=9;rom[i][8]=0xfe;rom[i][9]=0xe7;
        CHECK(!api->open(service,i,&host,&cpu[i]) && !api->cpu->start(cpu[i]) && !api->cpu->map(cpu[i],0,sizeof(rom[i]),rom[i],5) && !api->cpu->reset(cpu[i],LQ_RESET_POWER));
    }
    LqCpuServiceTimeSample before,after,peer,repeat;
    CHECK(!timeApi->sample(service,0,&before) && !before.own.now_ps && !before.own.phase && !before.global.now_ps && before.own.frequency_hz==12000000);
    CHECK(!one(api->cpu,cpu[0]) && !timeApi->sample(service,0,&after));
    CHECK(after.session_cycles==1 && after.own.now_ps==83333 && after.own.period_num==250000 && after.own.denominator==3 && after.own.phase==1);
    CHECK(!after.global.now_ps && !after.global.phase && after.own.now_ps>after.global.now_ps);
    CHECK(!timeApi->sample(service,0,&repeat) && !memcmp(&after,&repeat,sizeof(after)));
    CHECK(!timeApi->sample(service,1,&peer) && !peer.own.now_ps && !peer.session_cycles);
    CHECK(!one(api->cpu,cpu[1]) && !one(api->cpu,cpu[0]) && !timeApi->sample(service,0,&after));
    CHECK(after.session_cycles==2 && after.own.now_ps==166666 && after.own.phase==2 && after.own.denominator==3);
    end=GetTickCount64()+8000;while((status=api->cpu->close(&cpu[0]))==-EAGAIN){CHECK(GetTickCount64()<end);Sleep(1);}CHECK(!status);
    CHECK(!timeApi->sample(service,0,&repeat) && !repeat.bound && repeat.generation==1 && !repeat.session_cycles && repeat.own.now_ps==after.own.now_ps && repeat.own.phase==2);
    CHECK(!api->open(service,0,&host,&cpu[0]) && !timeApi->sample(service,0,&repeat) && repeat.bound && repeat.generation==2 && !repeat.session_cycles && repeat.own.now_ps==after.own.now_ps && repeat.own.phase==2);
    for(unsigned i=0;i<2;++i){end=GetTickCount64()+8000;while((status=api->cpu->close(&cpu[i]))==-EAGAIN){CHECK(GetTickCount64()<end);Sleep(1);}CHECK(!status && !cpu[i]);}
    end=GetTickCount64()+8000;while((status=api->close(&service))==-EAGAIN){CHECK(GetTickCount64()<end);Sleep(1);}CHECK(!status && !service);
    free(image);puts("FRACTIONAL_SERVICE hz=12000000 period=250000/3 ownDistinctFromGlobal=1 phases=1,2 dormantPreserved=1 rebindGeneration=2 terminalClosed=1");return 0;
}
