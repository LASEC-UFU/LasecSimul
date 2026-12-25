/* Diagnostic only: injected native realization failures through service API.
 * Included after arm_runtime.c, never in the public provider build.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "hw/arm/armv7m.h"
static unsigned probe_stage,probe_slot,probe_seen,probe_guard_checks;
#ifndef SERVICE_BUILD_GUARDS
#define SERVICE_BUILD_GUARDS 1
#endif
#define PROBE_REQUIRE(value) do {if(!(value))abort();}while(0)
static void service_build_guard_probe(void)
{
#if SERVICE_BUILD_GUARDS
    LqCpuService *s=active_service;PROBE_REQUIRE(s && s->instances[s->made]);
    LqTcgArmCore *core=lq_tcg_arm_instance_core(s->instances[s->made]);
    PROBE_REQUIRE(lq_tcg_arm_service_failed_build(core,NULL));++probe_guard_checks;
    PROBE_REQUIRE(!lq_tcg_arm_service_failed_build(NULL,NULL));++probe_guard_checks;
    s->building=false;PROBE_REQUIRE(!lq_tcg_arm_service_failed_build(core,NULL));s->building=true;++probe_guard_checks;
    s->ready=true;PROBE_REQUIRE(!lq_tcg_arm_service_failed_build(core,NULL));s->ready=false;++probe_guard_checks;
    s->closing=true;PROBE_REQUIRE(!lq_tcg_arm_service_failed_build(core,NULL));s->closing=false;++probe_guard_checks;
    unsigned thread=s->building_thread;s->building_thread^=1u;
    PROBE_REQUIRE(!lq_tcg_arm_service_failed_build(core,NULL));s->building_thread=thread;++probe_guard_checks;
    if(s->made) {
        PROBE_REQUIRE(!lq_tcg_arm_service_failed_build(core,s->cpus[0]));++probe_guard_checks;
        current_cpu=s->cpus[0];PROBE_REQUIRE(!lq_tcg_arm_service_failed_build(core,NULL));current_cpu=NULL;++probe_guard_checks;
    }
#endif
}
#include "probe-hooks.inc"
#ifndef SERVICE_CLEANUP_READY
#define SERVICE_CLEANUP_READY(s) ((s)->failed_cleanup_ready)
#endif

__declspec(dllexport) int lq_tcg_service_failure_probe(const void *image,size_t size,unsigned stage,unsigned mode,unsigned count,unsigned slot)
{
    if(!count || count>2 || slot>=count || ((mode&8) && (!slot || count!=2)))return 30;
    bool caller_fiber=IsThreadAFiber(),converted=false;
    if((mode&2) && !caller_fiber) {
        if(!ConvertThreadToFiberEx(NULL,FIBER_FLAG_FLOAT_SWITCH))return 31;
        converted=true;
    }
    bool entered_fiber=IsThreadAFiber();
    LqCpuCreateInfo cores[2]={{LQ_CPU_CHECKED_API_VERSION,"cortex-m4f",image,size},{LQ_CPU_CHECKED_API_VERSION,"cortex-m4f",image,size}};
    LqCpuServiceInfo info={LQ_CPU_SERVICE_API_VERSION,count,cores};LqCpuService *service=NULL;
    int status=lq_tcg_arm_service_new(&info,&service);if(status || !service)return 32;
    probe_stage=stage;probe_slot=slot;probe_seen=probe_guard_checks=0;empty_fault=0;status=lq_tcg_arm_service_start(service);
    if(status!=-EIO || empty_fault)return 33;
    LqTcgArmSession *binding=(void *)(uintptr_t)1;
    const LqCpuHost host={NULL,service_unmapped_read,service_unmapped_write};
    if(lq_tcg_arm_service_bind(service,0,&host,&binding)!=-EBUSY || binding!=(void *)(uintptr_t)1)return 34;
    unsigned cpus=0;CPUState *cpu;
    bql_lock();CPU_FOREACH(cpu)++cpus;bql_unlock();
    if(!(mode&1) && cpus!=slot+(stage>=5))return 41;
    printf("SERVICE_FAILURE_START stage=%u requested=%u slot=%u status=%d cpus=%u booted=%u cleanupReady=%u guards=%u\n",stage,count,slot,status,cpus,service->booted,SERVICE_CLEANUP_READY(service),probe_guard_checks);
    fflush(stdout);
    Object *pin=NULL;
    unsigned pinned_slot=(mode&8)?0:slot;
    if((mode&12) && service->instances[pinned_slot]) {
        pin=OBJECT(lq_tcg_arm_instance_core(service->instances[pinned_slot]));bql_lock();object_ref(pin);bql_unlock();
    }
    unsigned attempts=0;bool pin_blocked=false;
    do {
        status=lq_tcg_arm_service_close(&service);++attempts;
        if(mode&1) {
            printf("SERVICE_FAILURE_OBSERVATION stage=%u close=%d retained=%u\n",stage,status,service!=NULL);fflush(stdout);
            return status==-ENOTSUP && service?0:35;
        }
        if(pin && (status==-EAGAIN || status==-EBUSY) && service &&
           lq_tcg_arm_instance_phase(service->instances[pinned_slot])==LQ_ARM_INSTANCE_CPU_RELEASED) {
            pin_blocked=true;bql_lock();object_unref(pin);bql_unlock();pin=NULL;
        }
        if(status && status!=-EAGAIN && status!=-EBUSY) {
            printf("SERVICE_FAILURE_REFUSED stage=%u slot=%u status=%d closed=%u ownerExited=%u\n",stage,slot,status,service->closed,service->owner_exited);
            for(unsigned i=0;i<count;++i)printf("SERVICE_FAILURE_PHASE slot=%u phase=%u\n",i,lq_tcg_arm_instance_phase(service->instances[i]));
            fflush(stdout);return 36;
        }
        if(status)g_usleep(1000);
    }while(status && attempts<3000);
    if(status || service || active_service || first_cpu || current_cpu || pin ||
       !lq_tcg_runtime_closing() || IsThreadAFiber()!=entered_fiber || ((mode&12) && !pin_blocked))return 37;
    /* Terminal cleanup is not runtime restart. A new unstarted handle can
     * be released, but it must not reopen the process bootstrap claim. */
    if(lq_tcg_arm_service_new(&info,&service) || !service || lq_tcg_arm_service_start(service)!=-EBUSY ||
       lq_tcg_arm_service_close(&service) || service)return 38;
    if(converted && !ConvertFiberToThread())return 39;
    if(IsThreadAFiber()!=caller_fiber)return 40;
    printf("SERVICE_FAILURE_RESULT stage=%u requested=%u slot=%u handlesCleared=1 cpus=0 ownerRestored=1 terminal=1 pinBlocked=%u guards=%u restartRefused=1\n",stage,count,slot,pin_blocked,probe_guard_checks);
    fflush(stdout);return 0;
}
