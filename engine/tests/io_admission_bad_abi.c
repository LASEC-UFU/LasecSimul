/* Rejection-only DLL: create always fails and is counted; no guest execution.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <string.h>
#include "lqemu/cpu_io_admission.h"
#include "lqemu/cpu_service.h"
#include "lqemu/cpu_clock.h"
#ifndef BAD_FIELD
#define BAD_FIELD 0
#endif
static unsigned creates;
__declspec(dllexport) unsigned lq_test_creates(void){return creates;}
static int create(const LqCpuCreateInfo *i,const LqCpuHost *h,LqCpu **c){(void)i;(void)h;(void)c;++creates;return -ENOTSUP;}
static int start(LqCpu *c){(void)c;return -ENOTSUP;}
static int close_cpu(LqCpu **c){(void)c;return -ENOTSUP;}
static int reset(LqCpu *c,LqReset r){(void)c;(void)r;return -ENOTSUP;}
static int map(LqCpu *c,uint32_t a,uint32_t n,void *p,unsigned v){(void)c;(void)a;(void)n;(void)p;(void)v;return -ENOTSUP;}
static int run(LqCpu *c,uint64_t n,LqCpuCheckedRun *r){(void)c;(void)n;(void)r;return -ENOTSUP;}
static bool request_exit(LqCpu *c){(void)c;return false;}
static int irq(LqCpu *c,unsigned n,bool v){(void)c;(void)n;(void)v;return -ENOTSUP;}
static int cycles(LqCpu *c,uint64_t *v){(void)c;(void)v;return -ENOTSUP;}
static int get(LqCpu *c,unsigned n,uint64_t *v,unsigned *b){(void)c;(void)n;(void)v;(void)b;return -ENOTSUP;}
static int set(LqCpu *c,unsigned n,uint64_t v){(void)c;(void)n;(void)v;return -ENOTSUP;}
static int debug(LqCpu *c,uint32_t a,void *p,size_t n,bool w){(void)c;(void)a;(void)p;(void)n;(void)w;return -ENOTSUP;}
static int bp(LqCpu *c,uint32_t a,bool on){(void)c;(void)a;(void)on;return -ENOTSUP;}
static int wp(LqCpu *c,uint32_t a,uint32_t n,unsigned b,bool on){(void)c;(void)a;(void)n;(void)b;(void)on;return -ENOTSUP;}
static int invalidate(LqCpu *c,uint32_t a,size_t n){(void)c;(void)a;(void)n;return -ENOTSUP;}
static int save(LqCpu *c,void *p,size_t n,size_t *s){(void)c;(void)p;(void)n;(void)s;return -ENOTSUP;}
static int load(LqCpu *c,const void *p,size_t n){(void)c;(void)p;(void)n;return -ENOTSUP;}
static int idle(LqCpu *c,uint64_t n,LqCpuIdleResult *r){(void)c;(void)n;(void)r;return -ENOTSUP;}
#define METHODS .create=create,.start=start,.close=close_cpu,.reset=reset,.map=map,.run=run,.request_exit=request_exit,.set_irq=irq,.cycles=cycles,.get_reg=get,.set_reg=set,.debug_access=debug,.breakpoint=bp,.watchpoint=wp,.invalidate=invalidate,.save=save,.load=load,.idle=idle
static const char *const models[]={"cortex-m4f",NULL};
static const LqCpuEngineChecked exclusive={.api_version=2,.name="tcg-arm",.models=models,.exclusive_native_runtime=true,METHODS};
static const LqCpuEngineChecked shared={.api_version=2,.name="tcg-arm-service",.models=models,.exclusive_native_runtime=true,METHODS};
__declspec(dllexport) const LqCpuEngineChecked *lq_cpu_engine_checked(const char *name,uint32_t v)
{return name && v==2 && !strcmp(name,"tcg-arm")?&exclusive:NULL;}
static int service_create(const LqCpuServiceInfo *i,LqCpuService **s){(void)i;(void)s;++creates;return -ENOTSUP;}
static int service_start(LqCpuService *s){(void)s;return -ENOTSUP;}
static int service_open(LqCpuService *s,uint32_t n,const LqCpuHost *h,LqCpu **c){(void)s;(void)n;(void)h;(void)c;return -ENOTSUP;}
static int service_close(LqCpuService **s){(void)s;return -ENOTSUP;}
__declspec(dllexport) const LqCpuServiceApi *lq_cpu_service_api(const char *name,uint32_t v)
{
    static const LqCpuServiceApi api={1,sizeof(LqCpuServiceApi),LQ_CPU_SERVICE_REUSABLE_SESSIONS|LQ_CPU_SERVICE_SERIAL_OWNER,1,
        LQ_CPU_SERVICE_BASIC_OPS|LQ_CPU_SERVICE_CLOCK_OPS,&shared,service_create,service_start,service_open,service_close};
    return name && v==1 && !strcmp(name,"tcg-arm")?&api:NULL;
}
static int clock_get(LqCpu *c,LqCpuClockState *s){(void)c;(void)s;return -ENOTSUP;}
static int clock_set(LqCpu *c,uint64_t n,LqCpuClockState *s){(void)c;(void)n;(void)s;return -ENOTSUP;}
__declspec(dllexport) const LqCpuClockApi *lq_cpu_clock_api(const char *name,uint32_t v)
{static const LqCpuClockApi api={1,clock_get,clock_set};return name && v==1?&api:NULL;}
static int io_get(LqCpu *c,LqCpuIoAdmissionState *s){(void)c;(void)s;return -ENOTSUP;}
static int io_set(LqCpu *c,const LqCpuIoAdmissionConfig *i,LqCpuIoAdmissionState *s){(void)c;(void)i;(void)s;return -ENOTSUP;}
__declspec(dllexport) const LqCpuIoAdmissionApi *lq_cpu_io_admission_api(const char *name,uint32_t v)
{
    static const LqCpuIoAdmissionApi api={BAD_FIELD==0?2:1,BAD_FIELD==1?0:sizeof(LqCpuIoAdmissionApi),
        BAD_FIELD==2?0x80000000u:1,BAD_FIELD==3?1:0,BAD_FIELD==4?NULL:io_get,BAD_FIELD==5?NULL:io_set};
    return name && v==1?&api:NULL;
}
