/* Diagnostic only: injected native realization failures through service API.
 * Included after arm_runtime.c, never in the public provider build.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "hw/arm/armv7m.h"
#include "probe-hooks.inc"
#ifndef SERVICE_CLEANUP_READY
#define SERVICE_CLEANUP_READY(s) ((s)->failed_cleanup_ready)
#endif

__declspec(dllexport) int lq_tcg_service_failure_probe(const void *image,size_t size,unsigned stage,unsigned mode)
{
    bool caller_fiber=IsThreadAFiber(),converted=false;
    if((mode&2) && !caller_fiber) {
        if(!ConvertThreadToFiberEx(NULL,FIBER_FLAG_FLOAT_SWITCH))return 31;
        converted=true;
    }
    bool entered_fiber=IsThreadAFiber();
    LqCpuCreateInfo core={LQ_CPU_CHECKED_API_VERSION,"cortex-m4f",image,size};
    LqCpuServiceInfo info={LQ_CPU_SERVICE_API_VERSION,1,&core};LqCpuService *service=NULL;
    int status=lq_tcg_arm_service_new(&info,&service);if(status || !service)return 32;
    empty_fault=stage;status=lq_tcg_arm_service_start(service);
    if(status!=-EIO || empty_fault)return 33;
    LqTcgArmSession *binding=(void *)(uintptr_t)1;
    const LqCpuHost host={NULL,service_unmapped_read,service_unmapped_write};
    if(lq_tcg_arm_service_bind(service,0,&host,&binding)!=-EBUSY || binding!=(void *)(uintptr_t)1)return 34;
    unsigned cpus=0;CPUState *cpu;
    bql_lock();CPU_FOREACH(cpu)++cpus;bql_unlock();
    printf("SERVICE_FAILURE_START stage=%u status=%d cpus=%u booted=%u cleanupReady=%u\n",stage,status,cpus,service->booted,SERVICE_CLEANUP_READY(service));
    fflush(stdout);
    Object *pin=NULL;
    if((mode&4) && service->instances[0]) {
        pin=OBJECT(lq_tcg_arm_instance_core(service->instances[0]));bql_lock();object_ref(pin);bql_unlock();
    }
    unsigned attempts=0;bool pin_blocked=false;
    do {
        status=lq_tcg_arm_service_close(&service);++attempts;
        if(mode&1) {
            printf("SERVICE_FAILURE_OBSERVATION stage=%u close=%d retained=%u\n",stage,status,service!=NULL);fflush(stdout);
            return status==-ENOTSUP && service?0:35;
        }
        if(pin && (status==-EAGAIN || status==-EBUSY) && service &&
           lq_tcg_arm_instance_phase(service->instances[0])==LQ_ARM_INSTANCE_CPU_RELEASED) {
            pin_blocked=true;bql_lock();object_unref(pin);bql_unlock();pin=NULL;
        }
        if(status && status!=-EAGAIN && status!=-EBUSY)return 36;
        if(status)g_usleep(1000);
    }while(status && attempts<3000);
    if(status || service || active_service || first_cpu || current_cpu || pin ||
       !lq_tcg_runtime_closing() || IsThreadAFiber()!=entered_fiber || ((mode&4) && !pin_blocked))return 37;
    /* Terminal cleanup is not runtime restart. A new unstarted handle can
     * be released, but it must not reopen the process bootstrap claim. */
    if(lq_tcg_arm_service_new(&info,&service) || !service || lq_tcg_arm_service_start(service)!=-EBUSY ||
       lq_tcg_arm_service_close(&service) || service)return 38;
    if(converted && !ConvertFiberToThread())return 39;
    if(IsThreadAFiber()!=caller_fiber)return 40;
    printf("SERVICE_FAILURE_RESULT stage=%u handlesCleared=1 cpus=0 ownerRestored=1 terminal=1 pinBlocked=%u restartRefused=1\n",stage,pin_blocked);
    fflush(stdout);return 0;
}
