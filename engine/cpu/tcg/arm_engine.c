/* Checked public Cortex-M4F/M3 provider, exclusive native runtime profile.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "accel/tcg/tcg-accel-ops.h"
#include "lqemu/cpu_checked.h"
#include "lqemu/cpu_clock.h"
#include "arm_runtime.h"
#include "arm_instance.h"
#include "arm_core_chip.h"
#include "arm_io_admission.h"

struct LqCpu {
    LqTcgArmRuntime *runtime;
    bool attempted,ready,held;
    int accepts_exit;
};
typedef enum Operation {
    HOLD,RELEASE,RESET,MAP,RUN,IRQ,CYCLES,GET,SET,DEBUG,BREAK,WATCH,INVALIDATE,SAVE,LOAD,IDLE,CLOCK_GET,CLOCK_SET,IDLE_QUERY,IO_ADMISSION_GET,IO_ADMISSION_CONFIG,IO_ADMISSION_RUN
} Operation;
typedef struct Call {
    Operation op;
    uint32_t address,size;
    uint64_t value;
    unsigned access,reg;
    bool on;
    void *buffer;
    const void *input;
    size_t length;
    uint64_t *counter;
    unsigned *bits;
    size_t *needed;
    LqCpuCheckedRun run;
    LqCpuIdleResult idle;
    LqCpuIdleState idle_state;
    LqCpuIoAdmissionState admission;
    LqClock clock;
    uint64_t physical_hz;
} Call;

static int dispatch(LqTcgArmInstance *in,void *opaque)
{
    Call *c=opaque;
    switch(c->op){
    case MAP:case SET:case BREAK:case WATCH:case INVALIDATE:case SAVE:case LOAD:case CLOCK_SET:
        if(lq_tcg_arm_io_admission_enabled(in))return -EBUSY;break;
    case DEBUG:if(c->on && lq_tcg_arm_io_admission_enabled(in))return -EBUSY;break;
    default:break;
    }
    switch(c->op) {
    case HOLD:return lq_tcg_arm_instance_native_hold(in,true);
    case RELEASE:return lq_tcg_arm_instance_native_hold(in,false);
    case RESET:return lq_tcg_arm_instance_reset(in,c->value);
    case MAP:return lq_tcg_arm_instance_map(in,c->address,c->size,c->buffer,c->access);
    case IRQ:return lq_tcg_arm_instance_set_irq(in,c->reg,c->on);
    case CYCLES:
        if(!c->counter)return -EINVAL;
        *c->counter=lq_tcg_arm_instance_cycles(in);return 0;
    case GET:return lq_tcg_arm_instance_get_reg(in,c->reg,c->counter,c->bits);
    case SET:return lq_tcg_arm_instance_set_reg(in,c->reg,c->value);
    case DEBUG:return lq_tcg_arm_instance_debug_access(in,c->address,c->buffer,c->length,c->on);
    case BREAK:return lq_tcg_arm_instance_breakpoint(in,c->address,c->on);
    case WATCH:return lq_tcg_arm_instance_watchpoint(in,c->address,c->size,c->access,c->on);
    case INVALIDATE:return lq_tcg_arm_instance_invalidate(in,c->address,c->length);
    case SAVE:return lq_tcg_arm_instance_save(in,c->buffer,c->length,c->needed);
    case LOAD:return lq_tcg_arm_instance_load(in,c->input,c->length);
    case CLOCK_GET:case CLOCK_SET:return lq_tcg_arm_instance_frequency(in,c->value,c->op==CLOCK_SET,&c->clock,&c->physical_hz);
    case IDLE_QUERY:return lq_tcg_arm_instance_idle_query(in,&c->idle_state);
    case IO_ADMISSION_GET:return lq_tcg_arm_io_admission_get(in,c->buffer);
    case IO_ADMISSION_CONFIG:return lq_tcg_arm_io_admission_configure(in,c->input,c->buffer);
    case IO_ADMISSION_RUN: {
        if(!c->input)return -EINVAL;
        LqCpuIoAdmissionState state;int status=lq_tcg_arm_io_admission_configure(in,c->input,&state);
        if(status)return status;
        int runStatus=lq_tcg_arm_instance_native_sync(in);
        if(!runStatus){LqTcgArmRunResult answer;
            runStatus=lq_tcg_arm_instance_run(in,c->value,tcg_cpu_exec,&answer);
            if(runStatus>=0)c->run=(LqCpuCheckedRun){.result=answer.result,.has_stop=answer.has_stop,
                .native_service=runStatus==LQ_CPU_RUN_SERVICE?answer.native.exception:0,
                .time_status=lq_tcg_arm_instance_native_sync(in)};
        }
        int receipt=lq_tcg_arm_io_admission_get(in,&c->admission);
        LqCpuIoAdmissionConfig disable=*(const LqCpuIoAdmissionConfig *)c->input;
        disable.generation=state.generation;disable.revision=state.revision;disable.enabled=0;
        int disabled=lq_tcg_arm_io_admission_configure(in,&disable,&state);
        if(receipt || disabled || c->admission.error)return receipt?receipt:disabled?disabled:c->admission.error;
        c->admission.generation=state.generation;c->admission.revision=state.revision;
        return runStatus;
    }
    case RUN: {
        int status=lq_tcg_arm_instance_native_sync(in);if(status)return status;
        LqTcgArmRunResult answer;
        status=lq_tcg_arm_instance_run(in,c->value,tcg_cpu_exec,&answer);
        if(status<0)return status;
        c->run=(LqCpuCheckedRun){.result=answer.result,.has_stop=answer.has_stop,
            .native_service=status==LQ_CPU_RUN_SERVICE?answer.native.exception:0,
            .time_status=lq_tcg_arm_instance_native_sync(in)};
        return status;
    }
    case IDLE: {
        int status=lq_tcg_arm_instance_native_sync(in);if(status)return status;
        return lq_tcg_arm_instance_native_idle(in,c->value,&c->idle.cycles,&c->idle.wakeup);
    }
    }
    return -EINVAL;
}
static int invoke(LqCpu *cpu,Call *call)
{
    if(!cpu)return -EINVAL;
    if(!cpu->ready)return -EBUSY;
    return lq_tcg_arm_runtime_call(cpu->runtime,dispatch,call);
}
static int engine_create(const LqCpuCreateInfo *info,const LqCpuHost *host,LqCpu **out)
{
    if(!info || !out || info->api_version!=LQ_CPU_CHECKED_API_VERSION || !info->model)return -EINVAL;
    LqTcgArmCoreConfig config;int status=lq_tcg_arm_core_config_image(info->descriptor,info->descriptor_size,&config);
    if(status)return status;
    if(strcmp(info->model,config.model))return -ENOTSUP;
    LqCpu *cpu=g_try_new0(LqCpu,1);if(!cpu)return -ENOMEM;
    status=lq_tcg_arm_runtime_new(info->descriptor,info->descriptor_size,host,&cpu->runtime);
    if(status){g_free(cpu);return status;}
    *out=cpu;return 0;
}
static int engine_start(LqCpu *cpu)
{
    if(!cpu)return -EINVAL;
    if(cpu->attempted)return -EALREADY;
    cpu->attempted=true;
    int status=lq_tcg_arm_runtime_start(cpu->runtime);if(status)return status;
    Call call={.op=HOLD};status=lq_tcg_arm_runtime_call(cpu->runtime,dispatch,&call);
    if(!status){cpu->held=true;cpu->ready=true;qatomic_store_release(&cpu->accepts_exit,1);}
    return status;
}
static int engine_close(LqCpu **slot)
{
    if(!slot)return -EINVAL;
    LqCpu *cpu=*slot;if(!cpu)return 0;
    if(cpu->held) {
        Call call={.op=RELEASE};int status=lq_tcg_arm_runtime_call(cpu->runtime,dispatch,&call);
        if(status)return status;
        cpu->held=false;cpu->ready=false;qatomic_store_release(&cpu->accepts_exit,0);
    }
    int status=lq_tcg_arm_runtime_close(&cpu->runtime);
    if(!status){g_free(cpu);*slot=NULL;}
    return status;
}
static bool engine_exit(LqCpu *cpu)
{
    return cpu && qatomic_load_acquire(&cpu->accepts_exit) && lq_tcg_arm_runtime_request_exit(cpu->runtime);
}
static int engine_reset(LqCpu *cpu,LqReset reset)
{Call c={.op=RESET,.value=reset};return invoke(cpu,&c);}
static int engine_map(LqCpu *cpu,uint32_t base,uint32_t size,void *host,unsigned access)
{Call c={.op=MAP,.address=base,.size=size,.buffer=host,.access=access};return invoke(cpu,&c);}
static int engine_run(LqCpu *cpu,uint64_t budget,LqCpuCheckedRun *out)
{
    if(!out)return -EINVAL;
    Call c={.op=RUN,.value=budget};int status=invoke(cpu,&c);
    if(status>=0)*out=c.run;
    return status;
}
static int engine_irq(LqCpu *cpu,unsigned line,bool level)
{Call c={.op=IRQ,.reg=line,.on=level};return invoke(cpu,&c);}
static int engine_cycles(LqCpu *cpu,uint64_t *out)
{Call c={.op=CYCLES,.counter=out};return invoke(cpu,&c);}
static int engine_get(LqCpu *cpu,unsigned reg,uint64_t *value,unsigned *bits)
{Call c={.op=GET,.reg=reg,.counter=value,.bits=bits};return invoke(cpu,&c);}
static int engine_set(LqCpu *cpu,unsigned reg,uint64_t value)
{Call c={.op=SET,.reg=reg,.value=value};return invoke(cpu,&c);}
static int engine_debug(LqCpu *cpu,uint32_t address,void *buffer,size_t size,bool write)
{Call c={.op=DEBUG,.address=address,.buffer=buffer,.length=size,.on=write};return invoke(cpu,&c);}
static int engine_break(LqCpu *cpu,uint32_t address,bool on)
{Call c={.op=BREAK,.address=address,.on=on};return invoke(cpu,&c);}
static int engine_watch(LqCpu *cpu,uint32_t address,uint32_t size,unsigned access,bool on)
{Call c={.op=WATCH,.address=address,.size=size,.access=access,.on=on};return invoke(cpu,&c);}
static int engine_invalidate(LqCpu *cpu,uint32_t address,size_t size)
{Call c={.op=INVALIDATE,.address=address,.length=size};return invoke(cpu,&c);}
static int engine_save(LqCpu *cpu,void *buffer,size_t size,size_t *needed)
{Call c={.op=SAVE,.buffer=buffer,.length=size,.needed=needed};return invoke(cpu,&c);}
static int engine_load(LqCpu *cpu,const void *buffer,size_t size)
{Call c={.op=LOAD,.input=buffer,.length=size};return invoke(cpu,&c);}
static int engine_idle(LqCpu *cpu,uint64_t maximum,LqCpuIdleResult *out)
{
    if(!out)return -EINVAL;
    Call c={.op=IDLE,.value=maximum};int status=invoke(cpu,&c);
    if(!status)*out=c.idle;
    return status;
}
static const char *const models[]={"cortex-m4f","cortex-m3",NULL};
static int engine_idle_query(LqCpu *cpu,LqCpuIdleState *out)
{
    if(!out)return -EINVAL;
    Call call={.op=IDLE_QUERY};const int status=invoke(cpu,&call);
    if(!status)*out=call.idle_state;return status;
}
static const LqCpuIdleApi service_idle_api;
__declspec(dllexport) const LqCpuIdleApi *lq_cpu_idle_api(const char *engine,uint32_t version)
{
    static const LqCpuIdleApi api={LQ_CPU_IDLE_API_VERSION,sizeof(LqCpuIdleApi),engine_idle_query};
    if(!engine || version!=LQ_CPU_IDLE_API_VERSION)return NULL;
    if(!strcmp(engine,"tcg-arm-service"))return &service_idle_api;
    return !strcmp(engine,"tcg-arm")?&api:NULL;
}
static int clock_call(LqCpu *cpu,uint64_t hz,bool change,LqCpuClockState *out)
{
    if(!out)return -EINVAL;
    Call c={.op=change?CLOCK_SET:CLOCK_GET,.value=hz};const int status=invoke(cpu,&c);
    if(!status)*out=(LqCpuClockState){c.clock.now_ps,c.clock.period_num,c.clock.hz,c.clock.phase,c.physical_hz};
    return status;
}
static int clock_get(LqCpu *cpu,LqCpuClockState *out){return clock_call(cpu,0,false,out);}
static int clock_set(LqCpu *cpu,uint64_t hz,LqCpuClockState *out){return clock_call(cpu,hz,true,out);}
static const LqCpuClockApi service_clock_api;
const LqCpuClockApi *lq_cpu_clock_api(const char *engine,uint32_t version)
{
    static const LqCpuClockApi api={LQ_CPU_CLOCK_API_VERSION,clock_get,clock_set};
    if(!engine || version!=LQ_CPU_CLOCK_API_VERSION)return NULL;
    if(!strcmp(engine,"tcg-arm-service"))return &service_clock_api;
    return !strcmp(engine,"tcg-arm")?&api:NULL;
}
const LqCpuEngineChecked lq_cpu_engine_tcg_arm_checked={
    .api_version=LQ_CPU_CHECKED_API_VERSION,.name="tcg-arm",.models=models,
    .cycles_per_instruction_exact=false,.exclusive_native_runtime=true,
    .create=engine_create,.start=engine_start,.close=engine_close,.reset=engine_reset,
    .map=engine_map,.run=engine_run,.request_exit=engine_exit,.set_irq=engine_irq,
    .cycles=engine_cycles,.get_reg=engine_get,.set_reg=engine_set,.debug_access=engine_debug,
    .breakpoint=engine_break,.watchpoint=engine_watch,.invalidate=engine_invalidate,
    .save=engine_save,.load=engine_load,.idle=engine_idle,
};

static int io_admission_get(LqCpu *cpu,LqCpuIoAdmissionState *out)
{if(!out)return -EINVAL;Call call={.op=IO_ADMISSION_GET,.buffer=out};return invoke(cpu,&call);}
static int io_admission_configure(LqCpu *cpu,const LqCpuIoAdmissionConfig *config,LqCpuIoAdmissionState *out)
{if(!config || !out)return -EINVAL;Call call={.op=IO_ADMISSION_CONFIG,.input=config,.buffer=out};return invoke(cpu,&call);}
static int io_admission_run(LqCpu *cpu,const LqCpuIoAdmissionConfig *config,uint64_t budget,LqCpuCheckedRun *run,LqCpuIoAdmissionState *receipt)
{
    if(!config || !run || !receipt)return -EINVAL;
    Call call={.op=IO_ADMISSION_RUN,.value=budget,.input=config};int status=invoke(cpu,&call);
    if(status>=0){*run=call.run;*receipt=call.admission;}return status;
}
static const LqCpuIoAdmissionApi service_io_admission_api;
/* The opt-in definition pins this export after all historical ordinals.
 * Legacy definitions keep their exact old export surface. */
const LqCpuIoAdmissionApi *lq_cpu_io_admission_api(const char *name,uint32_t version)
{
    static const LqCpuIoAdmissionApi api={LQ_CPU_IO_ADMISSION_API_VERSION,sizeof(LqCpuIoAdmissionApi),LQ_CPU_IO_ADMISSION_EXPERIMENTAL,0,io_admission_get,io_admission_configure,io_admission_run};
    if(!name || version!=LQ_CPU_IO_ADMISSION_API_VERSION)return NULL;
    if(!strcmp(name,"tcg-arm-service"))return &service_io_admission_api;
    return !strcmp(name,"tcg-arm")?&api:NULL;
}
#include "arm_service_cpu.inc"
