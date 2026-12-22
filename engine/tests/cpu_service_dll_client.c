/* Public service ABI and lifecycle preflights, real native DLL.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <windows.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lqemu/cpu_service.h"
#include "lqemu/cpu_service_time.h"
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
typedef const LqCpuServiceApi *(*Lookup)(const char *,uint32_t);
typedef const LqCpuServiceTimeApi *(*TimeLookup)(const char *,uint32_t);
typedef const LqCpuServiceSyncApi *(*SyncLookup)(const char *,uint32_t);
static uint32_t read_host(void *opaque,uint32_t address,unsigned size,uint64_t cycle,LqMmioResult *out){return 0;}
static void write_host(void *opaque,uint32_t address,uint32_t value,unsigned size,uint64_t cycle,LqMmioResult *out){}
typedef struct Foreign {const LqCpuServiceApi *api;LqCpuService *copy;int status;const LqCpuServiceSyncApi *sync;int joined;LqCpuServiceTimeSample sample;} Foreign;
static DWORD WINAPI foreign(void *opaque){Foreign *state=opaque;state->status=state->api->close(&state->copy);state->joined=state->sync->join(state->copy,0,&state->sample);return 0;}
int wmain(int argc,wchar_t **argv)
{
    CHECK(argc==3);FILE *file=_wfopen(argv[2],L"rb");CHECK(file);CHECK(!fseek(file,0,SEEK_END));long length=ftell(file);CHECK(length>0);rewind(file);
    unsigned char *image=malloc((size_t)length);CHECK(image && fread(image,1,(size_t)length,file)==(size_t)length);fclose(file);
    HMODULE module=LoadLibraryExW(argv[1],NULL,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);CHECK(module);
    Lookup lookup=(Lookup)(void *)GetProcAddress(module,"lq_cpu_service_api");CHECK(lookup);
    CHECK(!lookup(NULL,1) && !lookup("unknown",1) && !lookup("tcg-arm",0) && !lookup("tcg-arm",2));
    const LqCpuServiceApi *api=lookup("tcg-arm",1);CHECK(api && api->struct_size==sizeof(*api) && api->max_cores==2 && api->cpu && api->cpu->api_version==2);
    TimeLookup timeLookup=(TimeLookup)(void *)GetProcAddress(module,"lq_cpu_service_time_api");CHECK(timeLookup);
    CHECK(!timeLookup(NULL,1) && !timeLookup("unknown",1) && !timeLookup("tcg-arm",0) && !timeLookup("tcg-arm",2));
    const LqCpuServiceTimeApi *timeApi=timeLookup("tcg-arm",1);CHECK(timeApi && timeApi->api_version==1 && timeApi->struct_size==sizeof(*timeApi) && timeApi->sample);
    CHECK(sizeof(*timeApi)==16 && sizeof(LqCpuServiceTimeSample)==120);
    SyncLookup syncLookup=(SyncLookup)(void *)GetProcAddress(module,"lq_cpu_service_sync_api");CHECK(syncLookup);
    CHECK(!syncLookup(NULL,1) && !syncLookup("wrong",1) && !syncLookup("tcg-arm",0) && !syncLookup("tcg-arm",2));
    const LqCpuServiceSyncApi *syncApi=syncLookup("tcg-arm",1);CHECK(syncApi && syncApi->api_version==1 && syncApi->struct_size==24 && syncApi->join && syncApi->begin);
    LqCpuServiceTimeSample time,unchanged;memset(&time,0xa5,sizeof(time));unchanged=time;
    CHECK(api->flags&LQ_CPU_SERVICE_REUSABLE_SESSIONS);CHECK(!(api->supported_cpu_ops&(LQ_CPU_SERVICE_CLOCK_OPS|LQ_CPU_SERVICE_SNAPSHOT_OPS)));
    CHECK((api->supported_cpu_ops&(LQ_CPU_SERVICE_TIMER_OPS|LQ_CPU_SERVICE_IDLE_OPS))==(LQ_CPU_SERVICE_TIMER_OPS|LQ_CPU_SERVICE_IDLE_OPS));
    LqCpuCreateInfo cores[2]={{2,"cortex-m4f",image,(size_t)length},{2,"cortex-m4f",image,(size_t)length}};
    LqCpuServiceInfo info={1,2,cores};LqCpuService *service=(void *)(uintptr_t)0x1234;
    info.api_version=2;CHECK(api->create(&info,&service)==-EINVAL && service==(void *)(uintptr_t)0x1234);info.api_version=1;
    info.core_count=0;CHECK(api->create(&info,&service)==-EINVAL && service==(void *)(uintptr_t)0x1234);
    info.core_count=3;CHECK(api->create(&info,&service)==-EINVAL && service==(void *)(uintptr_t)0x1234);info.core_count=2;
    cores[1].model="wrong";CHECK(api->create(&info,&service)==-ENOTSUP && service==(void *)(uintptr_t)0x1234);cores[1].model="cortex-m4f";
    CHECK(api->create(&info,&service)==0);CHECK(timeApi->sample(service,0,&time)==-EBUSY && !memcmp(&time,&unchanged,sizeof(time)));CHECK(api->close(&service)==0 && !service && api->close(&service)==0);
    CHECK(api->create(&info,&service)==0);memset(image,0,(size_t)length);
    ULONGLONG end=GetTickCount64()+8000;int status;
    while((status=api->start(service))==-EAGAIN){CHECK(GetTickCount64()<end);Sleep(1);}CHECK(status==0 && api->start(service)==-EALREADY);
    const char *clock=getenv("LASECSIMUL_LQEMU_CLOCK");int rational=clock && !strcmp(clock,"rational");
    CHECK(timeApi->sample(service,0,NULL)==-EINVAL && timeApi->sample(service,2,&time)==-EINVAL && !memcmp(&time,&unchanged,sizeof(time)));
    status=timeApi->sample(service,0,&time);
    if(rational){CHECK(!status && time.struct_size==120 && !time.bound && !time.generation && !time.session_cycles);}
    else {CHECK(status==-ENOTSUP && !memcmp(&time,&unchanged,sizeof(time)));}
    time=unchanged;CHECK(syncApi->join(service,0,&time)==-EBUSY && !memcmp(&time,&unchanged,sizeof(time)));
    status=syncApi->begin(service,&time);
    if(rational){CHECK(!status && !time.bound && !time.session_cycles && time.own.now_ps==time.global.now_ps && time.own.phase==time.global.phase);}
    else {CHECK(status==-ENOTSUP && !memcmp(&time,&unchanged,sizeof(time)));}
    Foreign state={api,service,0,syncApi,0,{0}};state.sample=unchanged;HANDLE thread=CreateThread(NULL,0,foreign,&state,0,NULL);CHECK(thread && WaitForSingleObject(thread,8000)==WAIT_OBJECT_0);CloseHandle(thread);
    CHECK(state.status==-EPERM && state.copy==service && state.joined==-EPERM && !memcmp(&state.sample,&unchanged,sizeof(unchanged)));
    LqCpuHost host={NULL,read_host,write_host};LqCpu *cpu=(void *)(uintptr_t)0x5678;
    CHECK(api->cpu->create(cores,&host,&cpu)==-ENOTSUP && cpu==(void *)(uintptr_t)0x5678);
    CHECK(api->open(service,2,&host,&cpu)==-EINVAL && cpu==(void *)(uintptr_t)0x5678);
    CHECK(api->open(service,0,&host,&cpu)==0 && api->cpu->start(cpu)==0 && api->cpu->start(cpu)==-EALREADY);
    time=unchanged;status=syncApi->join(service,0,&time);
    if(rational){CHECK(!status && time.bound && time.generation==1 && !time.session_cycles);}
    else {CHECK(status==-ENOTSUP && !memcmp(&time,&unchanged,sizeof(time)));}
    time=unchanged;CHECK(syncApi->begin(service,&time)==-EBUSY && !memcmp(&time,&unchanged,sizeof(time)));
    if(rational){CHECK(!timeApi->sample(service,0,&time) && time.bound && time.generation==1 && !time.session_cycles);}
    LqCpuService *before=service;CHECK(api->close(&service)==-EBUSY && service==before);
    LqCpuCheckedRun zero;CHECK(api->cpu->run(cpu,0,&zero)==0 && zero.has_stop && !zero.result.cycles && !zero.result.instructions);
    end=GetTickCount64()+8000;while((status=api->cpu->close(&cpu))==-EAGAIN){CHECK(GetTickCount64()<end);Sleep(1);}CHECK(status==0 && !cpu && api->cpu->close(&cpu)==0);
    CHECK(api->open(service,0,&host,&cpu)==0);if(rational){CHECK(!timeApi->sample(service,0,&time) && time.bound && time.generation==2 && !time.session_cycles);}end=GetTickCount64()+8000;
    while((status=api->cpu->close(&cpu))==-EAGAIN){CHECK(GetTickCount64()<end);Sleep(1);}CHECK(status==0 && !cpu);
    end=GetTickCount64()+8000;while((status=api->close(&service))==-EAGAIN){CHECK(GetTickCount64()<end);Sleep(1);}CHECK(status==0 && !service && api->close(&service)==0);
    free(image);printf("SERVICE_ABI size=%u version=1 lookupRefused=1 planPreflight=1 planCopied=1 unstartedClose=1 ownerRefused=1 busyPreserved=1 reopen=1 terminalClosed=1\n",(unsigned)sizeof(*api));
    printf("TIME_ABI table=16 sample=120 rational=%d generationChecked=2 outputPreserved=1\n",rational);
    puts("SYNC_ABI table=24 lookupRefused=1 unboundRefused=1 busyEpochRefused=1 ownerRefused=1 outputPreserved=1 noInstructionCharge=1");return 0;
}
