/* Optional public service adapter; the legacy checked table is unchanged.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "arm_service.h"
typedef struct ServiceCpu {
    LqCpuService *service;LqTcgArmSession *session;unsigned index;
    int accepts_exit;bool attempted,ready;
} ServiceCpu;
static int service_dispatch(LqTcgArmInstance *instance,void *opaque)
{
    Call *call=opaque;
    if(call->op==SAVE || call->op==LOAD || call->op==HOLD || call->op==RELEASE)return -ENOTSUP;
    if(call->op==IDLE)return lq_tcg_arm_instance_service_idle(instance,call->value,&call->idle.cycles,&call->idle.wakeup);
    if(call->op==RUN || call->op==IO_ADMISSION_RUN) {
        LqCpuIoAdmissionState admissionState;
        if(call->op==IO_ADMISSION_RUN){
            if(!call->input)return -EINVAL;
            int configured=lq_tcg_arm_io_admission_configure(instance,call->input,&admissionState);
            if(configured)return configured;
        }
        LqTcgArmRunResult answer;int status=lq_tcg_arm_instance_run(instance,call->value,tcg_cpu_exec,&answer);
        if(status>=0)call->run=(LqCpuCheckedRun){.result=answer.result,.has_stop=answer.has_stop,.native_service=status?answer.native.exception:0};
        int runStatus=status;
        const bool frontier=status>=0 && call->value && !answer.native.granted && !answer.result.cycles && !answer.result.instructions;
        if(frontier) {
            call->run.has_stop=false;call->run.native_service=LQ_CPU_SERVICE_FRONTIER;runStatus=LQ_CPU_RUN_SERVICE;
        }
        if(call->op==IO_ADMISSION_RUN){
            int receipt=lq_tcg_arm_io_admission_get(instance,&call->admission);
            LqCpuIoAdmissionConfig disable=*(const LqCpuIoAdmissionConfig *)call->input;
            disable.generation=admissionState.generation;disable.revision=admissionState.revision;disable.enabled=0;
            int disabled=lq_tcg_arm_io_admission_configure(instance,&disable,&admissionState);
            if(receipt || disabled || call->admission.error)return receipt?receipt:disabled?disabled:call->admission.error;
            call->admission.generation=admissionState.generation;call->admission.revision=admissionState.revision;
        }
        return runStatus;
    }
    return dispatch(instance,opaque);
}
static int service_invoke(LqCpu *handle,Call *call)
{
    ServiceCpu *cpu=(void *)handle;
    if(!cpu)return -EINVAL;
    if(!cpu->ready)return -EBUSY;
    return lq_tcg_arm_session_call(cpu->session,service_dispatch,call);
}
static int service_cpu_create(const LqCpuCreateInfo *info,const LqCpuHost *host,LqCpu **out){return -ENOTSUP;}
static int service_cpu_open(LqCpuService *service,uint32_t index,const LqCpuHost *host,LqCpu **out)
{
    if(!out)return -EINVAL;
    ServiceCpu *cpu=g_try_new0(ServiceCpu,1);if(!cpu)return -ENOMEM;
    int status=lq_tcg_arm_service_bind(service,index,host,&cpu->session);
    if(status){g_free(cpu);return status;}
    cpu->service=service;cpu->index=index;*out=(void *)cpu;return 0;
}
static int service_cpu_noop(LqTcgArmInstance *instance,void *opaque){return 0;}
static int service_cpu_start(LqCpu *handle)
{
    ServiceCpu *cpu=(void *)handle;if(!cpu)return -EINVAL;
    int owner=lq_tcg_arm_session_call(cpu->session,service_cpu_noop,NULL);if(owner)return owner;
    if(cpu->attempted)return -EALREADY;
    cpu->attempted=true;cpu->ready=true;qatomic_store_release(&cpu->accepts_exit,1);return 0;
}
static int service_cpu_close(LqCpu **slot)
{
    if(!slot)return -EINVAL;
    ServiceCpu *cpu=(void *)*slot;if(!cpu)return 0;
    int status=lq_tcg_arm_session_close(cpu->session);if(status)return status;
    qatomic_store_release(&cpu->accepts_exit,0);cpu->ready=false;
    status=lq_tcg_arm_session_release(&cpu->session);if(status)return status;
    lq_tcg_arm_service_unbind(cpu->service,cpu->index);g_free(cpu);*slot=NULL;return 0;
}
static bool service_cpu_exit(LqCpu *handle)
{ServiceCpu *cpu=(void *)handle;return cpu && qatomic_load_acquire(&cpu->accepts_exit) && lq_tcg_arm_session_request_exit(cpu->session);}
static int service_cpu_reset(LqCpu *cpu,LqReset kind){Call call={.op=RESET,.value=kind};return service_invoke(cpu,&call);}
static int service_cpu_map(LqCpu *cpu,uint32_t base,uint32_t size,void *host,unsigned access)
{Call call={.op=MAP,.address=base,.size=size,.buffer=host,.access=access};return service_invoke(cpu,&call);}
static int service_cpu_run(LqCpu *cpu,uint64_t budget,LqCpuCheckedRun *out)
{if(!out)return -EINVAL;Call call={.op=RUN,.value=budget};int status=service_invoke(cpu,&call);if(status>=0)*out=call.run;return status;}
static int service_cpu_irq(LqCpu *cpu,unsigned line,bool level){Call call={.op=IRQ,.reg=line,.on=level};return service_invoke(cpu,&call);}
static int service_cpu_cycles(LqCpu *cpu,uint64_t *out){Call call={.op=CYCLES,.counter=out};return service_invoke(cpu,&call);}
static int service_cpu_get(LqCpu *cpu,unsigned reg,uint64_t *out,unsigned *bits){Call call={.op=GET,.reg=reg,.counter=out,.bits=bits};return service_invoke(cpu,&call);}
static int service_cpu_set(LqCpu *cpu,unsigned reg,uint64_t value){Call call={.op=SET,.reg=reg,.value=value};return service_invoke(cpu,&call);}
static int service_cpu_debug(LqCpu *cpu,uint32_t address,void *buffer,size_t length,bool write){Call call={.op=DEBUG,.address=address,.buffer=buffer,.length=length,.on=write};return service_invoke(cpu,&call);}
static int service_cpu_break(LqCpu *cpu,uint32_t address,bool on){Call call={.op=BREAK,.address=address,.on=on};return service_invoke(cpu,&call);}
static int service_cpu_watch(LqCpu *cpu,uint32_t address,uint32_t size,unsigned access,bool on){Call call={.op=WATCH,.address=address,.size=size,.access=access,.on=on};return service_invoke(cpu,&call);}
static int service_cpu_invalidate(LqCpu *cpu,uint32_t address,size_t length){Call call={.op=INVALIDATE,.address=address,.length=length};return service_invoke(cpu,&call);}
static int service_cpu_save(LqCpu *cpu,void *buffer,size_t length,size_t *needed){Call call={.op=SAVE,.buffer=buffer,.length=length,.needed=needed};return service_invoke(cpu,&call);}
static int service_cpu_load(LqCpu *cpu,const void *buffer,size_t length){Call call={.op=LOAD,.input=buffer,.length=length};return service_invoke(cpu,&call);}
static int service_cpu_idle(LqCpu *cpu,uint64_t maximum,LqCpuIdleResult *out){if(!out)return -EINVAL;Call call={.op=IDLE,.value=maximum};int status=service_invoke(cpu,&call);if(!status)*out=call.idle;return status;}
static int service_clock_call(LqCpu *cpu,uint64_t hz,bool change,LqCpuClockState *out)
{
    if(!out)return -EINVAL;
    Call call={.op=change?CLOCK_SET:CLOCK_GET,.value=hz};const int status=service_invoke(cpu,&call);
    if(!status)*out=(LqCpuClockState){call.clock.now_ps,call.clock.period_num,call.clock.hz,call.clock.phase,call.physical_hz};
    return status;
}
static int service_clock_get(LqCpu *cpu,LqCpuClockState *out){return service_clock_call(cpu,0,false,out);}
static int service_clock_set(LqCpu *cpu,uint64_t hz,LqCpuClockState *out){return service_clock_call(cpu,hz,true,out);}
static const LqCpuClockApi service_clock_api={LQ_CPU_CLOCK_API_VERSION,service_clock_get,service_clock_set};
static int service_idle_query(LqCpu *cpu,LqCpuIdleState *out)
{
    if(!out)return -EINVAL;
    Call call={.op=IDLE_QUERY};const int status=service_invoke(cpu,&call);
    if(!status)*out=call.idle_state;return status;
}
static const LqCpuIdleApi service_idle_api={LQ_CPU_IDLE_API_VERSION,sizeof(LqCpuIdleApi),service_idle_query};
static const LqCpuEngineChecked service_cpu_api={
    .api_version=LQ_CPU_CHECKED_API_VERSION,.name="tcg-arm-service",.models=models,
    .cycles_per_instruction_exact=false,.exclusive_native_runtime=true,
    .create=service_cpu_create,.start=service_cpu_start,.close=service_cpu_close,.reset=service_cpu_reset,
    .map=service_cpu_map,.run=service_cpu_run,.request_exit=service_cpu_exit,.set_irq=service_cpu_irq,
    .cycles=service_cpu_cycles,.get_reg=service_cpu_get,.set_reg=service_cpu_set,.debug_access=service_cpu_debug,
    .breakpoint=service_cpu_break,.watchpoint=service_cpu_watch,.invalidate=service_cpu_invalidate,
    .save=service_cpu_save,.load=service_cpu_load,.idle=service_cpu_idle,
};
__declspec(dllexport) const LqCpuServiceApi *lq_cpu_service_api(const char *name,uint32_t version)
{
    static const LqCpuServiceApi api={LQ_CPU_SERVICE_API_VERSION,sizeof(LqCpuServiceApi),
        LQ_CPU_SERVICE_REUSABLE_SESSIONS|LQ_CPU_SERVICE_MULTIPLE_CORES|LQ_CPU_SERVICE_SERIAL_OWNER|LQ_CPU_SERVICE_EXPERIMENTAL,
        2,LQ_CPU_SERVICE_BASIC_OPS|LQ_CPU_SERVICE_DEBUG_OPS|LQ_CPU_SERVICE_IRQ_OPS|LQ_CPU_SERVICE_IDLE_OPS|LQ_CPU_SERVICE_TIMER_OPS|LQ_CPU_SERVICE_CLOCK_OPS,&service_cpu_api,
        lq_tcg_arm_service_new,lq_tcg_arm_service_start,service_cpu_open,lq_tcg_arm_service_close};
    return name && !strcmp(name,"tcg-arm") && version==LQ_CPU_SERVICE_API_VERSION?&api:NULL;
}
__declspec(dllexport) const LqCpuServiceTimeApi *lq_cpu_service_time_api(const char *name,uint32_t version)
{
    static const LqCpuServiceTimeApi api={LQ_CPU_SERVICE_TIME_API_VERSION,sizeof(LqCpuServiceTimeApi),lq_tcg_arm_service_time};
    return name && !strcmp(name,"tcg-arm") && version==LQ_CPU_SERVICE_TIME_API_VERSION?&api:NULL;
}
__declspec(dllexport) const LqCpuServiceSyncApi *lq_cpu_service_sync_api(const char *name,uint32_t version)
{
    static const LqCpuServiceSyncApi api={LQ_CPU_SERVICE_SYNC_API_VERSION,sizeof(LqCpuServiceSyncApi),lq_tcg_arm_service_join,lq_tcg_arm_service_begin};
    return name && !strcmp(name,"tcg-arm") && version==LQ_CPU_SERVICE_SYNC_API_VERSION?&api:NULL;
}

static int service_io_admission_get(LqCpu *cpu,LqCpuIoAdmissionState *out)
{if(!out)return -EINVAL;Call call={.op=IO_ADMISSION_GET,.buffer=out};return service_invoke(cpu,&call);}
static int service_io_admission_configure(LqCpu *cpu,const LqCpuIoAdmissionConfig *config,LqCpuIoAdmissionState *out)
{if(!config || !out)return -EINVAL;Call call={.op=IO_ADMISSION_CONFIG,.input=config,.buffer=out};return service_invoke(cpu,&call);}
static int service_io_admission_run(LqCpu *cpu,const LqCpuIoAdmissionConfig *config,uint64_t budget,LqCpuCheckedRun *run,LqCpuIoAdmissionState *receipt)
{if(!config || !run || !receipt)return -EINVAL;Call call={.op=IO_ADMISSION_RUN,.value=budget,.input=config};int status=service_invoke(cpu,&call);
    if(status>=0){*run=call.run;*receipt=call.admission;}return status;}
static const LqCpuIoAdmissionApi service_io_admission_api={LQ_CPU_IO_ADMISSION_API_VERSION,sizeof(LqCpuIoAdmissionApi),LQ_CPU_IO_ADMISSION_EXPERIMENTAL,0,service_io_admission_get,service_io_admission_configure,service_io_admission_run};
