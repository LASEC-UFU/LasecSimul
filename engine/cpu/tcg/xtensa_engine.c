/* Experimental checked Xtensa CPU profile, one native boot per process.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "xtensa_runtime.h"
#include "xtensa_core_chip.h"
#include "lqemu/cpu_checked.h"
#include "lqemu/cpu_idle.h"
#include "lqemu/cpu_service_time.h"
#define HANDLE_CLOSED (UINT64_C(1)<<63)
struct LqCpu {LqTcgXtensaRuntime *runtime;LqCpuService *service;unsigned owner,index;bool attempted;int accepts_exit;uint64_t requests;};
static int service_cpu_start(LqCpu *);
static int service_cpu_close(LqCpu **);
static int instance(LqCpu *cpu,LqTcgXtensaInstance **out)
{
    if(!cpu)return -EINVAL;
    int status=lq_tcg_xtensa_runtime_instance_at(cpu->runtime,cpu->index,out);if(status)return status;
    if(cpu->service && (!cpu->attempted || (qatomic_load_acquire(&cpu->requests)&HANDLE_CLOSED)))return -EBUSY;
    return 0;
}
static int create(const LqCpuCreateInfo *info,const LqCpuHost *host,LqCpu **out)
{
    if(!info || !out || !info->model || info->api_version!=LQ_CPU_CHECKED_API_VERSION)return -EINVAL;
    LqTcgXtensaCoreConfig config;int status=lq_tcg_xtensa_core_config_image(info->descriptor,info->descriptor_size,0,&config);if(status)return status;
    if(strcmp(info->model,config.model))return -ENOTSUP;
    LqCpu *cpu=g_try_new0(LqCpu,1);if(!cpu)return -ENOMEM;
    status=lq_tcg_xtensa_runtime_new(info->descriptor,info->descriptor_size,host,&cpu->runtime);
    if(status){g_free(cpu);return status;}*out=cpu;return 0;
}
static int start(LqCpu *cpu)
{
    if(!cpu)return -EINVAL;
    if(cpu->service)return service_cpu_start(cpu);
    if(cpu->attempted)return cpu->owner==qemu_get_thread_id()?-EALREADY:-EPERM;
    cpu->attempted=true;cpu->owner=qemu_get_thread_id();int status=lq_tcg_xtensa_runtime_start(cpu->runtime);
    if(!status)qatomic_store_release(&cpu->accepts_exit,1);
    return status;
}
static int close_cpu(LqCpu **slot)
{
    if(!slot)return -EINVAL;
    LqCpu *cpu=*slot;if(!cpu)return 0;
    if((cpu->attempted || cpu->service) && cpu->owner!=qemu_get_thread_id())return -EPERM;
    qatomic_store_release(&cpu->accepts_exit,0);
    if(qatomic_fetch_or(&cpu->requests,HANDLE_CLOSED)&~HANDLE_CLOSED)return -EAGAIN;
    if(cpu->service)return service_cpu_close(slot);
    int status=lq_tcg_xtensa_runtime_close(&cpu->runtime);
    if(!status){g_free(cpu);*slot=NULL;}return status;
}
static bool request_exit(LqCpu *cpu)
{
    if(!cpu || !qatomic_load_acquire(&cpu->accepts_exit))return false;
    uint64_t state=qatomic_load_acquire(&cpu->requests);
    for(;;){
        if((state&HANDLE_CLOSED) || state==HANDLE_CLOSED-1)return false;
        uint64_t prior=qatomic_cmpxchg(&cpu->requests,state,state+1);if(prior==state)break;state=prior;
    }
    bool accepted=lq_tcg_xtensa_runtime_request_exit_at(cpu->runtime,cpu->index);qatomic_fetch_sub(&cpu->requests,1);return accepted;
}
#define INSTANCE() LqTcgXtensaInstance *in;int status=instance(cpu,&in);if(status)return status
static int reset(LqCpu *cpu,LqReset kind){INSTANCE();return lq_tcg_xtensa_instance_reset(in,kind);}
static int map(LqCpu *cpu,uint32_t a,uint32_t n,void *host,unsigned access){INSTANCE();return lq_tcg_xtensa_instance_map(in,a,n,host,access);}
static int run(LqCpu *cpu,uint64_t limit,LqCpuCheckedRun *out)
{
    if(!out)return -EINVAL;
    INSTANCE();LqTcgXtensaRunResult result;status=lq_tcg_xtensa_instance_run(in,limit,&result);
    if(status<0)return status;
    *out=(LqCpuCheckedRun){.result=result.result,.has_stop=result.has_stop,.native_service=result.native.exception,
        .time_status=lq_tcg_xtensa_instance_native_sync(in)};
    if(cpu->service && limit && !result.native.granted && !result.result.cycles && !result.result.instructions){out->has_stop=false;out->native_service=LQ_CPU_SERVICE_FRONTIER;return LQ_CPU_RUN_SERVICE;}
    return status;
}
static int irq(LqCpu *cpu,unsigned line,bool level){INSTANCE();return lq_tcg_xtensa_instance_set_irq(in,line,level);}
static int cycles(LqCpu *cpu,uint64_t *out){INSTANCE();return lq_tcg_xtensa_instance_cycles(in,out);}
static int get(LqCpu *cpu,unsigned reg,uint64_t *out,unsigned *bits){INSTANCE();return lq_tcg_xtensa_instance_get_reg(in,reg,out,bits);}
static int set(LqCpu *cpu,unsigned reg,uint64_t value){INSTANCE();return lq_tcg_xtensa_instance_set_reg(in,reg,value);}
static int debug(LqCpu *cpu,uint32_t a,void *buffer,size_t n,bool write){INSTANCE();return lq_tcg_xtensa_instance_debug(in,a,buffer,n,write);}
static int breakpoint(LqCpu *cpu,uint32_t a,bool on){INSTANCE();return lq_tcg_xtensa_instance_breakpoint(in,a,on);}
static int watchpoint(LqCpu *cpu,uint32_t a,uint32_t n,unsigned access,bool on){INSTANCE();return lq_tcg_xtensa_instance_watchpoint(in,a,n,access,on);}
static int invalidate(LqCpu *cpu,uint32_t a,size_t n){INSTANCE();return lq_tcg_xtensa_instance_invalidate(in,a,n);}
static int save(LqCpu *cpu,void *buffer,size_t n,size_t *needed){INSTANCE();return -ENOTSUP;}
static int load(LqCpu *cpu,const void *buffer,size_t n){INSTANCE();return -ENOTSUP;}
static int idle(LqCpu *cpu,uint64_t maximum,LqCpuIdleResult *out){INSTANCE();return lq_tcg_xtensa_instance_native_idle(in,maximum,out);}
static int clock_get(LqCpu *cpu,LqCpuClockState *out){INSTANCE();return lq_tcg_xtensa_instance_clock(in,out);}
static int clock_set(LqCpu *cpu,uint64_t hz,LqCpuClockState *out){INSTANCE();return -ENOTSUP;}
static int idle_query(LqCpu *cpu,LqCpuIdleState *out){INSTANCE();return lq_tcg_xtensa_instance_idle_query(in,out);}
static const char *const models[]={"esp32-lx6","esp32s3-lx7",NULL};
const LqCpuEngineChecked lq_cpu_engine_tcg_xtensa_checked={
    .api_version=LQ_CPU_CHECKED_API_VERSION,.name="tcg-xtensa",.models=models,
    .cycles_per_instruction_exact=false,.exclusive_native_runtime=true,
    .create=create,.start=start,.close=close_cpu,.reset=reset,.map=map,.run=run,.request_exit=request_exit,
    .set_irq=irq,.cycles=cycles,.get_reg=get,.set_reg=set,.debug_access=debug,.breakpoint=breakpoint,
    .watchpoint=watchpoint,.invalidate=invalidate,.save=save,.load=load,.idle=idle
};
const LqCpuClockApi *lq_cpu_clock_api(const char *name,uint32_t version)
{static const LqCpuClockApi api={LQ_CPU_CLOCK_API_VERSION,clock_get,clock_set};return name && (!strcmp(name,"tcg-xtensa") || !strcmp(name,"tcg-xtensa-service")) && version==LQ_CPU_CLOCK_API_VERSION?&api:NULL;}
const LqCpuIdleApi *lq_cpu_idle_api(const char *name,uint32_t version)
{static const LqCpuIdleApi api={LQ_CPU_IDLE_API_VERSION,sizeof(LqCpuIdleApi),idle_query};return name && (!strcmp(name,"tcg-xtensa") || !strcmp(name,"tcg-xtensa-service")) && version==LQ_CPU_IDLE_API_VERSION?&api:NULL;}
#include "xtensa_service.inc"
