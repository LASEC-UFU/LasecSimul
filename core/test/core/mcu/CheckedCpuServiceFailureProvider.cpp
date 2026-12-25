// Controlled ABI failures for the real Core service host; no MCU emulation.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "lqemu/cpu_service_time.h"
#include "lqemu/cpu_idle.h"
#include <cerrno>
#include <cstring>
#ifdef _MSC_VER
// Public declarations carry no DLL attribute. Export their existing C names
// at link time, avoiding an incompatible MSVC dllexport redeclaration.
#pragma comment(linker,"/export:lq_cpu_service_api")
#pragma comment(linker,"/export:lq_cpu_service_time_api")
#pragma comment(linker,"/export:lq_cpu_service_sync_api")
#pragma comment(linker,"/export:lq_cpu_clock_api")
#pragma comment(linker,"/export:lq_cpu_idle_api")
#define FIXTURE_EXPORT
#else
#define FIXTURE_EXPORT __declspec(dllexport)
#endif
struct LqCpuService {bool ready=false,closing=false;};
static LqCpuService instance;
static unsigned mode,creates,starts,closes;
extern "C" __declspec(dllexport) void service_fixture_mode(unsigned value){mode=value;}
extern "C" __declspec(dllexport) unsigned service_fixture_count(unsigned index)
{return index==0?creates:index==1?starts:closes;}
static int create(const LqCpuServiceInfo *info,LqCpuService **out)
{
    ++creates;
    if(!info || !info->core_count || !info->cores || !out)return -EINVAL;
    if(mode==7 && creates==1)return -EAGAIN;
    *out=&instance;return 0;
}
static int start(LqCpuService *s)
{++starts;if(mode==8 && starts==1)return -EAGAIN;s->ready=true;return 0;}
static int close(LqCpuService **slot)
{++closes;if(closes==1){(*slot)->closing=true;return -EAGAIN;}*slot=nullptr;return 0;}
static int sample(LqCpuService *s,uint32_t core,LqCpuServiceTimeSample *out)
{
    if(!s->ready || s->closing)return -EBUSY;
    LqCpuServiceTimeSample value{};value.struct_size=sizeof(value);value.core_index=core;value.generation=123;
    *out=value;return 0;
}
static int begin(LqCpuService *s,LqCpuServiceTimeSample *out){return sample(s,0,out);}
static LqCpuEngineChecked cpu=[] {
    LqCpuEngineChecked a{};a.api_version=LQ_CPU_CHECKED_API_VERSION;a.name="service-fixture";
    a.start=+[](LqCpu*){return -ENOTSUP;};a.close=+[](LqCpu**){return -ENOTSUP;};
    a.reset=+[](LqCpu*,LqReset){return -ENOTSUP;};a.map=+[](LqCpu*,uint32_t,uint32_t,void*,unsigned){return -ENOTSUP;};
    a.run=+[](LqCpu*,uint64_t,LqCpuCheckedRun*){return -ENOTSUP;};a.request_exit=+[](LqCpu*){return false;};
    a.cycles=+[](LqCpu*,uint64_t*){return -ENOTSUP;};a.set_irq=+[](LqCpu*,unsigned,bool){return -ENOTSUP;};
    a.get_reg=+[](LqCpu*,unsigned,uint64_t*,unsigned*){return -ENOTSUP;};a.set_reg=+[](LqCpu*,unsigned,uint64_t){return -ENOTSUP;};
    a.debug_access=+[](LqCpu*,uint32_t,void*,size_t,bool){return -ENOTSUP;};a.breakpoint=+[](LqCpu*,uint32_t,bool){return -ENOTSUP;};
    a.watchpoint=+[](LqCpu*,uint32_t,uint32_t,unsigned,bool){return -ENOTSUP;};a.invalidate=+[](LqCpu*,uint32_t,size_t){return -ENOTSUP;};
    a.save=+[](LqCpu*,void*,size_t,size_t*){return -ENOTSUP;};a.load=+[](LqCpu*,const void*,size_t){return -ENOTSUP;};
    a.idle=+[](LqCpu*,uint64_t,LqCpuIdleResult*){return -ENOTSUP;};return a;
}();
extern "C" FIXTURE_EXPORT const LqCpuServiceApi *lq_cpu_service_api(const char*,uint32_t)
{
    static LqCpuEngineChecked invalid=cpu;invalid.run=nullptr;
    static LqCpuServiceApi api{LQ_CPU_SERVICE_API_VERSION,sizeof(LqCpuServiceApi),
        LQ_CPU_SERVICE_REUSABLE_SESSIONS|LQ_CPU_SERVICE_SERIAL_OWNER,2,
        LQ_CPU_SERVICE_BASIC_OPS|LQ_CPU_SERVICE_IDLE_OPS|LQ_CPU_SERVICE_CLOCK_OPS,&cpu,
        create,start,+[](LqCpuService*,uint32_t,const LqCpuHost*,LqCpu**){return -ENOTSUP;},close};
    api.flags=mode==1?0:LQ_CPU_SERVICE_REUSABLE_SESSIONS|LQ_CPU_SERVICE_SERIAL_OWNER;
    api.cpu=mode==2?&invalid:&cpu;return &api;
}
extern "C" FIXTURE_EXPORT const LqCpuServiceTimeApi *lq_cpu_service_time_api(const char*,uint32_t)
{static LqCpuServiceTimeApi api{1,sizeof(api),sample};api.api_version=mode==3?999:1;return &api;}
extern "C" FIXTURE_EXPORT const LqCpuServiceSyncApi *lq_cpu_service_sync_api(const char*,uint32_t)
{static LqCpuServiceSyncApi api{1,sizeof(api),sample,begin};api.join=mode==4?nullptr:sample;return &api;}
extern "C" FIXTURE_EXPORT const LqCpuClockApi *lq_cpu_clock_api(const char*,uint32_t)
{
    static LqCpuClockApi api{1,+[](LqCpu*,LqCpuClockState*){return -ENOTSUP;},+[](LqCpu*,uint64_t,LqCpuClockState*){return -ENOTSUP;}};
    api.api_version=mode==5?999:1;return &api;
}
extern "C" FIXTURE_EXPORT const LqCpuIdleApi *lq_cpu_idle_api(const char*,uint32_t)
{static LqCpuIdleApi api{1,sizeof(api),+[](LqCpu*,LqCpuIdleState*){return -ENOTSUP;}};api.api_version=mode==6?999:1;return &api;}
