/* Test-only forwarding shim: inject a bounded zero-unit EXIT into a real
 * native service without advancing its CPU or clock. Not a product provider.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include "lqemu/cpu_service.h"
#include "lqemu/cpu_service_time.h"
#include "lqemu/cpu_idle.h"
#include "lqemu/cpu_clock.h"
typedef struct Slot {LqCpu *cpu;unsigned core,runs,injected,zero_exits,frontiers;} Slot;
static Slot slots[2];
static HMODULE native;
static LqCpuServiceApi api;
static LqCpuEngineChecked cpu_api;
static const LqCpuServiceApi *original;
static int injected_run(LqCpu *cpu,uint64_t budget,LqCpuCheckedRun *out)
{
    const char *value=getenv("LQEMU_TEST_EXIT_CONTROL");
    const unsigned control=value?(unsigned)strtoul(value,NULL,10):0;
    value=getenv("LQEMU_TEST_EXIT_BURST");const unsigned burst=value?(unsigned)strtoul(value,NULL,10):1;
    const char *mode=getenv("LQEMU_TEST_EXIT_MODE");const bool frontier=mode && !strcmp(mode,"frontier");
    for(unsigned i=0;i<2;++i)if(slots[i].cpu==cpu && budget){
        Slot *slot=&slots[i];++slot->runs;
        if(control && slot->core==(control-1)/16 && slot->runs>=((control-1)%16)+1 && slot->injected<burst){
            if(!out)return -EINVAL;
            *out=(LqCpuCheckedRun){.result={.stop=LQ_STOP_EXIT},.has_stop=!frontier,.native_service=frontier?LQ_CPU_SERVICE_FRONTIER:0};++slot->injected;
            fprintf(stderr,"HOST_EXIT_CONTROL core=%u run=%u cycles=0 instructions=0 frontier=%u\n",slot->core,slot->runs,(unsigned)frontier);
            return frontier?LQ_CPU_RUN_SERVICE:0;
        }
    }
    int result=original->cpu->run(cpu,budget,out);
    if(result>=0 && out)for(unsigned i=0;i<2;++i)if(slots[i].cpu==cpu){
        if(!result && out->has_stop && out->result.stop==LQ_STOP_EXIT && !out->result.cycles && !out->result.instructions)++slots[i].zero_exits;
        if(result==LQ_CPU_RUN_SERVICE && out->native_service==LQ_CPU_SERVICE_FRONTIER)++slots[i].frontiers;
    }
    return result;
}
static int open_cpu(LqCpuService *service,uint32_t core,const LqCpuHost *host,LqCpu **out)
{
    if(core>=2)return -ERANGE;
    int result=original->open(service,core,host,out);
    if(!result)slots[core]=(Slot){.cpu=*out,.core=core};
    return result;
}
static int close_cpu(LqCpu **slot)
{
    LqCpu *before=slot?*slot:NULL;int result=original->cpu->close(slot);
    if(!result)for(unsigned i=0;i<2;++i)if(slots[i].cpu==before){
        fprintf(stderr,"HOST_EXIT_STATS core=%u runs=%u injected=%u nativeZeroExits=%u nativeFrontiers=%u\n",i,slots[i].runs,slots[i].injected,slots[i].zero_exits,slots[i].frontiers);
        slots[i]=(Slot){0};
    }
    return result;
}
static FARPROC lookup(const char *name)
{
    if(!native){
        wchar_t path[32768];DWORD size=GetEnvironmentVariableW(L"LQEMU_TEST_REAL_PROVIDER",path,32768);
        if(!size || size>=32768)return NULL;
        native=LoadLibraryExW(path,NULL,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    }
    return native?GetProcAddress(native,name):NULL;
}
const LqCpuServiceApi *lq_cpu_service_api(const char *name,uint32_t version)
{
    typedef const LqCpuServiceApi *(*Lookup)(const char *,uint32_t);
    Lookup get=(Lookup)lookup("lq_cpu_service_api");original=get?get(name,version):NULL;
    if(!original || !original->cpu)return NULL;
    api=*original;cpu_api=*original->cpu;cpu_api.run=injected_run;cpu_api.close=close_cpu;api.cpu=&cpu_api;api.open=open_cpu;return &api;
}
const LqCpuServiceTimeApi *lq_cpu_service_time_api(const char *name,uint32_t version)
{typedef const LqCpuServiceTimeApi *(*Lookup)(const char *,uint32_t);Lookup get=(Lookup)lookup("lq_cpu_service_time_api");return get?get(name,version):NULL;}
const LqCpuServiceSyncApi *lq_cpu_service_sync_api(const char *name,uint32_t version)
{typedef const LqCpuServiceSyncApi *(*Lookup)(const char *,uint32_t);Lookup get=(Lookup)lookup("lq_cpu_service_sync_api");return get?get(name,version):NULL;}
const LqCpuIdleApi *lq_cpu_idle_api(const char *name,uint32_t version)
{typedef const LqCpuIdleApi *(*Lookup)(const char *,uint32_t);Lookup get=(Lookup)lookup("lq_cpu_idle_api");return get?get(name,version):NULL;}
const LqCpuClockApi *lq_cpu_clock_api(const char *name,uint32_t version)
{typedef const LqCpuClockApi *(*Lookup)(const char *,uint32_t);Lookup get=(Lookup)lookup("lq_cpu_clock_api");return get?get(name,version):NULL;}
