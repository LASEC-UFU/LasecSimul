/* Persistent direct native owner with separately retired firmware epochs.
 * SPDX-License-Identifier: GPL-3.0-or-later */
struct LqCpuService {
    LqTcgXtensaRuntime *runtime;
    uint64_t hz,generation;
    unsigned owner;
    int status;
    bool attempted,booted,ready,bound,closing;
};
static uint32_t dormant_read(void *o,uint32_t a,unsigned n,uint64_t c,LqMmioResult *r){g_assert_not_reached();}
static void dormant_write(void *o,uint32_t a,uint32_t v,unsigned n,uint64_t c,LqMmioResult *r){g_assert_not_reached();}
static int service_new(const LqCpuServiceInfo *info,LqCpuService **out)
{
    if(!info || !out || info->api_version!=LQ_CPU_SERVICE_API_VERSION || info->core_count!=1 || !info->cores)return -EINVAL;
    const LqCpuCreateInfo *core=info->cores;
    if(core->api_version!=LQ_CPU_CHECKED_API_VERSION || !core->model)return -EINVAL;
    LqTcgXtensaCoreConfig config;int status=lq_tcg_xtensa_core_config_image(core->descriptor,core->descriptor_size,0,&config);if(status)return status;
    if(strcmp(core->model,config.model))return -ENOTSUP;
    LqCpuService *s=g_try_new0(LqCpuService,1);if(!s)return -ENOMEM;
    const LqCpuHost host={NULL,dormant_read,dormant_write};
    status=lq_tcg_xtensa_runtime_new(core->descriptor,core->descriptor_size,&host,&s->runtime);
    if(status){g_free(s);return status;}s->hz=config.clock_hz;*out=s;return 0;
}
static int service_owner(LqCpuService *s)
{
    if(!s)return -EINVAL;
    if(s->attempted && s->owner!=qemu_get_thread_id())return -EPERM;
    if(!s->ready || s->closing)return -EBUSY;
    return 0;
}
static int service_start(LqCpuService *s)
{
    if(!s)return -EINVAL;
    if(s->attempted && s->owner!=qemu_get_thread_id())return -EPERM;
    if(s->closing)return -EBUSY;
    if(s->ready)return -EALREADY;
    if(!s->attempted){s->owner=qemu_get_thread_id();s->attempted=true;s->status=lq_tcg_xtensa_runtime_start(s->runtime);s->booted=!s->status;}
    if(s->status)return s->status;
    LqTcgXtensaInstance *in;int status=lq_tcg_xtensa_runtime_instance(s->runtime,&in);if(status)return status;
    status=lq_tcg_xtensa_instance_epoch_close(in);if(!status)s->ready=true;return status;
}
static int service_open(LqCpuService *s,uint32_t index,const LqCpuHost *host,LqCpu **out)
{
    if(!out || index)return -EINVAL;
    int status=service_owner(s);if(status)return status;
    if(s->bound)return -EBUSY;
    if(s->generation==UINT64_MAX)return -ERANGE;
    LqCpu *cpu=g_try_new0(LqCpu,1);if(!cpu)return -ENOMEM;
    LqTcgXtensaInstance *in;status=lq_tcg_xtensa_runtime_instance(s->runtime,&in);
    if(!status)status=lq_tcg_xtensa_instance_epoch_open(in,host);
    if(status){g_free(cpu);return status;}
    cpu->runtime=s->runtime;cpu->service=s;cpu->owner=s->owner;s->bound=true;++s->generation;*out=cpu;return 0;
}
static int service_cpu_start(LqCpu *cpu)
{
    int status=service_owner(cpu->service);if(status)return status;
    if(cpu->owner!=qemu_get_thread_id())return -EPERM;
    if(cpu->attempted)return -EALREADY;
    cpu->attempted=true;qatomic_store_release(&cpu->accepts_exit,1);return 0;
}
static int service_cpu_close(LqCpu **slot)
{
    LqCpu *cpu=*slot;LqCpuService *s=cpu->service;
    int status=service_owner(s);if(status)return status;
    LqTcgXtensaInstance *in;status=lq_tcg_xtensa_runtime_instance(cpu->runtime,&in);if(status)return status;
    status=lq_tcg_xtensa_instance_epoch_close(in);if(status)return status;
    s->bound=false;g_free(cpu);*slot=NULL;return 0;
}
static int service_close(LqCpuService **slot)
{
    if(!slot)return -EINVAL;
    LqCpuService *s=*slot;if(!s)return 0;
    if(s->attempted && s->owner!=qemu_get_thread_id())return -EPERM;
    if(s->bound)return -EBUSY;
    s->closing=true;s->ready=false;
    int status=lq_tcg_xtensa_runtime_close(&s->runtime);if(status)return status;
    g_free(s);*slot=NULL;return 0;
}
static int service_time(LqCpuService *s,uint32_t index,LqCpuServiceTimeSample *out,unsigned op)
{
    if(!out || index)return -EINVAL;
    int status=service_owner(s);if(status)return status;
    if((op==1 && !s->bound) || (op==2 && s->bound))return -EBUSY;
    LqTcgXtensaInstance *in;status=lq_tcg_xtensa_runtime_instance(s->runtime,&in);if(status)return status;
    LqTcgClockSample native;status=lq_tcg_xtensa_instance_service_time(in,op,&native);if(status)return status;
    if(native.mode!=LQ_TCG_CLOCK_RATIONAL)return -ENOTSUP;
    LqCpuServiceTimeSample sample={.struct_size=sizeof(sample),.generation=s->generation,.bound=s->bound,.bias_ns=native.bias_ns};
    sample.own=(LqCpuClockState){native.own.now_ps,native.own.period_num,native.own.hz,native.own.phase,s->hz};
    sample.global=(LqCpuClockState){native.global.now_ps,native.global.period_num,native.global.hz,native.global.phase,s->hz};
    if(s->bound){status=lq_tcg_xtensa_instance_cycles(in,&sample.session_cycles);if(status)return status;}
    *out=sample;return 0;
}
static int service_sample(LqCpuService *s,uint32_t index,LqCpuServiceTimeSample *out){return service_time(s,index,out,0);}
static int service_join(LqCpuService *s,uint32_t index,LqCpuServiceTimeSample *out){return service_time(s,index,out,1);}
static int service_begin(LqCpuService *s,LqCpuServiceTimeSample *out){return service_time(s,0,out,2);}
static int service_cpu_create(const LqCpuCreateInfo *i,const LqCpuHost *h,LqCpu **o){return -ENOTSUP;}
static const LqCpuEngineChecked service_cpu_api={
    .api_version=LQ_CPU_CHECKED_API_VERSION,.name="tcg-xtensa-service",.models=models,
    .cycles_per_instruction_exact=false,.exclusive_native_runtime=true,
    .create=service_cpu_create,.start=start,.close=close_cpu,.reset=reset,.map=map,.run=run,.request_exit=request_exit,
    .set_irq=irq,.cycles=cycles,.get_reg=get,.set_reg=set,.debug_access=debug,.breakpoint=breakpoint,
    .watchpoint=watchpoint,.invalidate=invalidate,.save=save,.load=load,.idle=idle
};
const LqCpuServiceApi *lq_cpu_service_api(const char *name,uint32_t version)
{
    static const LqCpuServiceApi api={LQ_CPU_SERVICE_API_VERSION,sizeof(api),
        LQ_CPU_SERVICE_REUSABLE_SESSIONS|LQ_CPU_SERVICE_SERIAL_OWNER|LQ_CPU_SERVICE_EXPERIMENTAL,1,
        LQ_CPU_SERVICE_BASIC_OPS|LQ_CPU_SERVICE_DEBUG_OPS|LQ_CPU_SERVICE_IRQ_OPS|LQ_CPU_SERVICE_TIMER_OPS|LQ_CPU_SERVICE_IDLE_OPS|LQ_CPU_SERVICE_CLOCK_OPS,
        &service_cpu_api,service_new,service_start,service_open,service_close};
    return name && !strcmp(name,"tcg-xtensa") && version==LQ_CPU_SERVICE_API_VERSION?&api:NULL;
}
const LqCpuServiceTimeApi *lq_cpu_service_time_api(const char *name,uint32_t version)
{
    static const LqCpuServiceTimeApi api={LQ_CPU_SERVICE_TIME_API_VERSION,sizeof(api),service_sample};
    return name && !strcmp(name,"tcg-xtensa") && version==LQ_CPU_SERVICE_TIME_API_VERSION?&api:NULL;
}
const LqCpuServiceSyncApi *lq_cpu_service_sync_api(const char *name,uint32_t version)
{
    static const LqCpuServiceSyncApi api={LQ_CPU_SERVICE_SYNC_API_VERSION,sizeof(api),service_join,service_begin};
    return name && !strcmp(name,"tcg-xtensa") && version==LQ_CPU_SERVICE_SYNC_API_VERSION?&api:NULL;
}
