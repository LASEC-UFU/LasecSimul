/* Native bootstrap/service ownership. Composed with arm_runtime.c to share
 * the single process bootstrap claim with the legacy provider.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "clock_capture.h"
#include "clock_idle.h"
enum { SERVICE_CORES=2 };
struct LqCpuService {
    void *images[SERVICE_CORES];size_t sizes[SERVICE_CORES];
    LqTcgArmCoreConfig config[SERVICE_CORES];
    LqTcgArmInstance *instances[SERVICE_CORES];CPUState *cpus[SERVICE_CORES];
    bool reserved[SERVICE_CORES];
    uint64_t generations[SERVICE_CORES];
    unsigned count,made,booted,owner,closed,failed,building_thread;
    int status,shutdown_status;
    bool started,building,ready,closing,converted,returned,owner_exited,stop_prepared;
    bool failed_cleanup_ready;
    void *host_fiber,*owner_fiber;
    QemuThread io;QemuSemaphore initialized,close_io,cleanup_ready,shutdown_request,shutdown_ready;
};
static LqCpuService *active_service;
bool lq_tcg_arm_service_active(void){return active_service!=NULL;}
static bool service_member(CPUState *cpu)
{
    if(!cpu || !active_service)return false;
    for(unsigned i=0;i<active_service->count;++i)if(cpu==active_service->cpus[i])return true;
    return false;
}
static unsigned service_cpu_mask(const LqCpuService *s)
{
    unsigned mask=0;
    for(unsigned i=0;i<s->count;++i)if(s->cpus[i])mask|=1u<<i;
    return mask;
}
bool lq_tcg_arm_service_failed_build(const LqTcgArmCore *core,CPUState *target)
{
    LqCpuService *s=active_service;
    if(!s || !bql_locked() || current_cpu || !s->building || s->ready || s->closing ||
       s->building_thread!=qemu_get_thread_id() || s->made>=s->count ||
       !s->instances[s->made] || lq_tcg_arm_instance_core(s->instances[s->made])!=core ||
       (target && service_member(target)))return false;
    for(unsigned i=0;i<s->count;++i)if(strcmp(s->config[i].model,"cortex-m4f"))return false;
    CPUState *cpu;unsigned peers=0;
    CPU_FOREACH(cpu) {
        if(cpu==target)continue;
        if(!service_member(cpu) || !cpu->created || cpu->running ||
           !qdev_is_realized(DEVICE(cpu)))return false;
        ++peers;
    }
    return peers==s->made;
}
bool lq_tcg_arm_service_admit(const LqTcgArmCoreConfig *config)
{
    LqCpuService *s=active_service;
    if(!s || !s->building || current_cpu || !s->made || s->made>=s->count ||
       config->clock_hz!=s->config[0].clock_hz)return false;
    CPUState *cpu;unsigned count=0;
    CPU_FOREACH(cpu){if(!service_member(cpu))return false;++count;}
    return count==s->made;
}
bool lq_tcg_arm_service_as_owner(CPUState *target)
{
    LqCpuService *s=active_service;
    if(!s || !bql_locked() || s->owner!=qemu_get_thread_id() || current_cpu!=target ||
       !service_member(target) || s->booted!=service_cpu_mask(s))return false;
    CPUState *cpu;unsigned count=0;
    CPU_FOREACH(cpu){if(!service_member(cpu) || cpu->running || !qemu_cpu_is_self(cpu))return false;++count;}
    return count==s->made;
}
bool lq_tcg_arm_service_terminal(CPUState *target)
{
    LqCpuService *s=active_service;
    if(!s || !s->closing || !bql_locked() || s->owner!=qemu_get_thread_id() || current_cpu ||
       !s->returned || s->closed!=service_cpu_mask(s) || !lqemu_inproc_vcpu_exited() ||
       !lqemu_inproc_io_cleanup_synchronized() || (target && !service_member(target)))return false;
    CPUState *cpu;
    CPU_FOREACH(cpu)if(!service_member(cpu) || cpu->running || !cpu->stopped || cpu->as ||
        cpu->cpu_ases || cpu->cpu_ases_count || !cpu_work_list_empty(cpu))return false;
    return true;
}
int lq_tcg_arm_service_split_threads(CPUState *target)
{
    if(!lq_tcg_arm_service_terminal(target))return -EBUSY;
    LqCpuService *s=active_service;bool shared=false;
    for(unsigned i=0;i<s->count;++i) {
        if(!s->instances[i])continue;
        LqTcgArmInstancePhase phase=lq_tcg_arm_instance_phase(s->instances[i]);
        if(phase!=LQ_ARM_INSTANCE_OWNER_CLOSED && phase!=LQ_ARM_INSTANCE_CPU_RETIRED)continue;
        CPUState *peer=s->cpus[i];if(peer==target)continue;
        if(peer->thread==target->thread || peer->halt_cond==target->halt_cond) {
            if(peer->thread!=target->thread || peer->halt_cond!=target->halt_cond)return -ENOTSUP;
            shared=true;
        }
    }
    if(shared) {
        target->thread=g_new0(QemuThread,1);target->halt_cond=g_new0(QemuCond,1);qemu_cond_init(target->halt_cond);
    }
    return 0;
}
static uint32_t service_unmapped_read(void *opaque,uint32_t address,unsigned size,uint64_t cycle,LqMmioResult *out)
{out->exit=true;return 0;}
static void service_unmapped_write(void *opaque,uint32_t address,uint32_t value,unsigned size,uint64_t cycle,LqMmioResult *out)
{out->exit=true;}
static void service_board(MachineState *machine)
{
    LqCpuService *s=active_service;g_assert(s);s->building=true;s->building_thread=qemu_get_thread_id();
    const LqCpuHost host={NULL,service_unmapped_read,service_unmapped_write};
    for(unsigned i=0;i<s->count;++i) {
        char name[24];snprintf(name,sizeof(name),"core-%u",i);Error *error=NULL;
        s->instances[i]=lq_tcg_arm_instance_new(OBJECT(machine),name,s->images[i],s->sizes[i],&host,&error);
        s->status=s->instances[i]?lq_tcg_arm_instance_realize(s->instances[i],&error):-ENOMEM;
        /* Match the single-core ARM runtime and the Xtensa provider: retain
         * the detailed QEMU realization reason in the host diagnostics. */
        if(error)error_report_err(error);
        if(s->status) {
            bool supported=true;
            for(unsigned j=0;j<s->count;++j)supported&=!strcmp(s->config[j].model,"cortex-m4f");
            CPUState *failed=s->instances[i]?lq_tcg_arm_core_failed_cpu(lq_tcg_arm_instance_core(s->instances[i])):NULL;
            if(failed) {
                int prepared=lq_tcg_arm_instance_prepare_failed(s->instances[i]);
                if(supported && !prepared) {
                    s->cpus[i]=failed;s->failed|=1u<<i;++s->made;s->failed_cleanup_ready=true;
                }
            } else if(supported) {
                while(s->instances[i]) {
                    int status=lq_tcg_arm_instance_phase(s->instances[i])==LQ_ARM_INSTANCE_FRESH?
                        lq_tcg_arm_instance_discard_fresh(&s->instances[i]):
                        lq_tcg_arm_instance_rollback_registered(&s->instances[i]);
                    if(!status)break;
                    if(status!=-EBUSY && status!=-EAGAIN)break;
                    bql_unlock();g_usleep(1000);bql_lock();
                }
                s->failed_cleanup_ready=s->instances[i]==NULL;
            }
            break;
        }
        s->cpus[i]=lq_tcg_arm_core_cpu(lq_tcg_arm_instance_core(s->instances[i]));++s->made;
    }
    s->building=false;
}
static void service_machine_class(ObjectClass *klass,void *opaque)
{
    MachineClass *mc=MACHINE_CLASS(klass);mc->desc="LQEMU retained ARM service";mc->init=service_board;
    mc->max_cpus=SERVICE_CORES;mc->default_cpus=1;mc->default_ram_size=0;mc->default_cpu_type=ARM_CPU_TYPE_NAME("cortex-m4");
}
static void service_register_machine(void)
{
    static const TypeInfo info={.name=MACHINE_TYPE_NAME("lqemu-arm-service"),.parent=TYPE_MACHINE,.class_init=service_machine_class};
    type_register_static(&info);
}
type_init(service_register_machine)
static void *service_io(void *opaque)
{
    LqCpuService *s=opaque;
    char words[][48]={"lqemu-service","-M","lqemu-arm-service","-smp","1","-S","-nodefaults","-display","none","-monitor","none","-serial","null","-accel","tcg,thread=single,tb-size=64","-icount","shift=0,align=off,sleep=off"};
    snprintf(words[4],sizeof(words[4]),"%u",s->count);char *argv[G_N_ELEMENTS(words)+1];
    for(unsigned i=0;i<G_N_ELEMENTS(words);++i)argv[i]=words[i];
    argv[G_N_ELEMENTS(words)]=NULL;
    lqemu_rcu_attach_main();qemu_init(G_N_ELEMENTS(words),argv);
    if(first_cpu && (!s->status || s->failed_cleanup_ready)) {
        runtime_require(lqemu_inproc_negotiate_stop_protocol()!=2,"service stop negotiation");vm_start();
    }
    bql_unlock();qemu_sem_post(&s->initialized);qemu_sem_wait(&s->close_io);bql_lock();
    if(first_cpu) {
        g_assert(lqemu_inproc_vcpu_quiescent());lqemu_inproc_io_cleanup_begin();qemu_cleanup(0);
        qemu_sem_post(&s->cleanup_ready);lqemu_inproc_io_cleanup_done();
    } else {
        runtime_require(lq_tcg_empty_io_cleanup_begin(),"begin empty service IO cleanup");qemu_cleanup(0);
        runtime_require(lq_tcg_empty_io_cleanup_done(),"finish empty service IO cleanup");qemu_sem_post(&s->cleanup_ready);
    }
    bql_unlock();
    do {
        qemu_sem_wait(&s->shutdown_request);bql_lock();LqTcgRuntimeShutdown progress={0};
        s->shutdown_status=lq_tcg_runtime_shutdown(&progress);bql_unlock();qemu_sem_post(&s->shutdown_ready);
    }while(s->shutdown_status);
    lqemu_rcu_detach_current();return NULL;
}
static void WINAPI service_fiber(void *opaque)
{
    LqCpuService *s=opaque;lqemu_inproc_vcpu_main(lqemu_inproc_vcpu_arg());s->returned=true;
    SwitchToFiber(s->host_fiber);abort();
}
int lq_tcg_arm_service_exec(CPUState *cpu)
{
    LqCpuService *s=active_service;g_assert(s && s->owner==qemu_get_thread_id());unsigned i=0;
    while(i<s->count && cpu!=s->cpus[i])++i;
    g_assert(i<s->count);icount_process_data(cpu);bql_lock();
    if(!(s->booted&(1u<<i))) {
        int status=lq_tcg_arm_instance_phase(s->instances[i])==LQ_ARM_INSTANCE_FAILED?
            0:lq_tcg_arm_instance_attach(s->instances[i]);
        if(status && !s->status)s->status=status;
        s->booted|=1u<<i;
    }
    cpu->halted=true;bql_unlock();icount_prepare_for_run(cpu,INT64_MAX);return EXCP_HALTED;
}
int lq_tcg_arm_service_new(const LqCpuServiceInfo *info,LqCpuService **out)
{
    if(!info || !out || info->api_version!=LQ_CPU_SERVICE_API_VERSION || !info->cores ||
       !info->core_count || info->core_count>SERVICE_CORES)return -EINVAL;
    LqTcgArmCoreConfig config[SERVICE_CORES];
    for(unsigned i=0;i<info->core_count;++i) {
        const LqCpuCreateInfo *core=&info->cores[i];
        if(core->api_version!=LQ_CPU_CHECKED_API_VERSION || !core->model)return -EINVAL;
        int status=lq_tcg_arm_core_config_image(core->descriptor,core->descriptor_size,&config[i]);if(status)return status;
        if(strcmp(core->model,config[i].model))return -ENOTSUP;
        if(i && config[i].clock_hz!=config[0].clock_hz)return -ENOTSUP;
    }
    LqCpuService *s=g_try_new0(LqCpuService,1);if(!s)return -ENOMEM;s->count=info->core_count;
    for(unsigned i=0;i<s->count;++i) {
        s->sizes[i]=info->cores[i].descriptor_size;s->images[i]=g_try_malloc(s->sizes[i]);
        if(!s->images[i]){for(unsigned j=0;j<i;++j)g_free(s->images[j]);g_free(s);return -ENOMEM;}
        memcpy(s->images[i],info->cores[i].descriptor,s->sizes[i]);s->config[i]=config[i];
    }
    *out=s;return 0;
}
int lq_tcg_arm_service_start(LqCpuService *s)
{
    if(!s || bql_locked())return -EINVAL;
    if(s->started && s->owner!=qemu_get_thread_id())return -EPERM;
    if(s->closing)return -EBUSY;
    if(s->ready)return -EALREADY;
    if(!s->started) {
        if(current_cpu || current_machine || lq_tcg_runtime_closing() || qatomic_cmpxchg(&runtime_claimed,0,1))return -EBUSY;
        s->owner=qemu_get_thread_id();s->converted=!IsThreadAFiber();
        s->host_fiber=s->converted?ConvertThreadToFiberEx(NULL,FIBER_FLAG_FLOAT_SWITCH):GetCurrentFiber();
        if(!s->host_fiber){qatomic_set(&runtime_claimed,0);return -EIO;}
        s->owner_fiber=CreateFiberEx(0,0,FIBER_FLAG_FLOAT_SWITCH,service_fiber,s);
        if(!s->owner_fiber){if(s->converted)runtime_require(!ConvertFiberToThread(),"restore failed service thread");qatomic_set(&runtime_claimed,0);return -ENOMEM;}
        qemu_sem_init(&s->initialized,0);qemu_sem_init(&s->close_io,0);qemu_sem_init(&s->cleanup_ready,0);
        qemu_sem_init(&s->shutdown_request,0);qemu_sem_init(&s->shutdown_ready,0);
        active_service=s;s->started=true;lqemu_rcu_detach_current();
        lqemu_inproc_set_fiber_mode(true);lqemu_inproc_set_host(s->host_fiber,runtime_wake,s);
        qemu_thread_create(&s->io,"lqemu-service-io",service_io,s,QEMU_THREAD_JOINABLE);qemu_sem_wait(&s->initialized);
        if(!lqemu_inproc_vcpu_arg()) {
            DeleteFiber(s->owner_fiber);s->owner_fiber=NULL;
            return s->status?s->status:-EIO;
        }
        if(s->status && !s->failed_cleanup_ready)return s->status;
        while(s->booted!=service_cpu_mask(s))SwitchToFiber(s->owner_fiber);
    }
    if(s->status)return s->status;
    for(unsigned i=0;i<s->count;++i){int status=lq_tcg_arm_session_prepare(s->instances[i]);if(status)return status;}
    s->ready=true;return 0;
}
int lq_tcg_arm_service_bind(LqCpuService *s,unsigned index,const LqCpuHost *host,LqTcgArmSession **out)
{
    if(!s || !host || !out || index>=s->count || bql_locked())return -EINVAL;
    if(!s->started || !s->ready || s->closing)return -EBUSY;
    if(s->owner!=qemu_get_thread_id())return -EPERM;
    if(s->reserved[index])return -EBUSY;
    if(s->generations[index]==UINT64_MAX)return -ERANGE;
    int status=lq_tcg_arm_session_open(s->instances[index],host,out);
    if(!status){s->reserved[index]=true;++s->generations[index];}return status;
}
static int service_time(LqCpuService *s,uint32_t index,LqCpuServiceTimeSample *out,bool join)
{
    if(!s || !out || index>=s->count || bql_locked())return -EINVAL;
    if(s->started && s->owner!=qemu_get_thread_id())return -EPERM;
    if(!s->ready || s->closing)return -EBUSY;
    if(join && !s->reserved[index])return -EBUSY;
    for(unsigned i=0;i<s->count;++i)if(s->cpus[i]->running)return -EBUSY;
    CPUState *previous=current_cpu;current_cpu=s->cpus[index];bql_lock();
    LqTcgClockSample native;int status=join?lq_tcg_clock_join_completed(current_cpu):0;
    if(!status)status=lq_tcg_clock_capture(current_cpu,&native);
    if(!status && native.mode!=LQ_TCG_CLOCK_RATIONAL)status=-ENOTSUP;
    LqCpuServiceTimeSample sample={.struct_size=sizeof(sample),.core_index=index,
        .bound=s->reserved[index],.generation=s->generations[index]};
    if(!status) {
        const uint64_t hz=lq_tcg_arm_instance_clock_hz(s->instances[index]);
        sample.own=(LqCpuClockState){native.own.now_ps,native.own.period_num,native.own.hz,native.own.phase,hz};
        sample.global=(LqCpuClockState){native.global.now_ps,native.global.period_num,native.global.hz,native.global.phase,hz};
        sample.bias_ns=native.bias_ns;
        if(sample.bound)sample.session_cycles=lq_tcg_arm_instance_cycles(s->instances[index]);
    }
    bql_unlock();current_cpu=previous;if(!status)*out=sample;return status;
}
int lq_tcg_arm_service_time(LqCpuService *s,uint32_t index,LqCpuServiceTimeSample *out)
{return service_time(s,index,out,false);}
int lq_tcg_arm_service_join(LqCpuService *s,uint32_t index,LqCpuServiceTimeSample *out)
{return service_time(s,index,out,true);}
int lq_tcg_arm_service_begin(LqCpuService *s,LqCpuServiceTimeSample *out)
{
    if(!s || !out || bql_locked())return -EINVAL;
    if(s->started && s->owner!=qemu_get_thread_id())return -EPERM;
    if(!s->ready || s->closing)return -EBUSY;
    for(unsigned i=0;i<s->count;++i)if(s->reserved[i] || s->cpus[i]->running || lq_tcg_arm_instance_phase(s->instances[i])!=LQ_ARM_INSTANCE_DORMANT)return -EBUSY;
    CPUState *previous=current_cpu;current_cpu=s->cpus[0];bql_lock();
    /* Retiring the last mapping can enqueue a TLB/AS update on a peer that
     * was already parked. Drain admitted native work on every dormant core
     * before sampling a new cohort; never execute guest code here. */
    for(unsigned pass=0;pass<16;++pass) {
        bool pending=false;
        for(unsigned i=0;i<s->count;++i){current_cpu=s->cpus[i];process_queued_cpu_work(current_cpu);}
        for(unsigned i=0;i<s->count;++i)pending|=!cpu_work_list_empty(s->cpus[i]);
        if(!pending)break;
    }
    current_cpu=s->cpus[0];
    int status=lq_tcg_clock_begin_completed(current_cpu);LqTcgClockSample native;
    if(!status && s->count==1)status=lq_tcg_arm_instance_restore_service_clock(s->instances[0],s->config[0].clock_hz);
    if(!status)status=lq_tcg_clock_capture(current_cpu,&native);
    LqCpuServiceTimeSample sample={.struct_size=sizeof(sample),.generation=s->generations[0]};
    if(!status) {
        sample.own=(LqCpuClockState){native.own.now_ps,native.own.period_num,native.own.hz,native.own.phase,s->config[0].clock_hz};
        sample.global=(LqCpuClockState){native.global.now_ps,native.global.period_num,native.global.hz,native.global.phase,s->config[0].clock_hz};
        sample.bias_ns=native.bias_ns;
    }
    bql_unlock();current_cpu=previous;if(!status)*out=sample;return status;
}
void lq_tcg_arm_service_unbind(LqCpuService *s,unsigned index)
{
    g_assert(s && index<s->count && s->owner==qemu_get_thread_id() && s->reserved[index]);s->reserved[index]=false;
}
int lq_tcg_arm_service_close(LqCpuService **slot)
{
    if(!slot || bql_locked())return -EINVAL;
    LqCpuService *s=*slot;if(!s)return 0;
    if(s->started && s->owner!=qemu_get_thread_id())return -EPERM;
    for(unsigned i=0;i<s->count;++i)if(s->reserved[i])return -EBUSY;
    if(s->started) {
        if(s->status && !s->failed_cleanup_ready)return -ENOTSUP;
        s->closing=true;s->ready=false;
        if(s->owner_fiber && !s->owner_exited) {
            for(unsigned i=0;i<s->count;++i)if(s->cpus[i] && !(s->closed&(1u<<i))) {
                int status=0;
                if(!(s->failed&(1u<<i))){status=lq_tcg_arm_session_prepare(s->instances[i]);if(status)return status;}
                current_cpu=s->cpus[i];bql_lock();
                status=(s->failed&(1u<<i))?lq_tcg_arm_instance_close_failed_owner(s->instances[i]):lq_tcg_arm_instance_close_owner(s->instances[i]);bql_unlock();
                if(status)return status;
                s->closed|=1u<<i;
            }
            if(!s->stop_prepared){lqemu_inproc_vcpu_prepare_stop();s->stop_prepared=true;}
            while(!lqemu_inproc_vcpu_quiescent())SwitchToFiber(s->owner_fiber);
            qemu_sem_post(&s->close_io);qemu_sem_wait(&s->cleanup_ready);bql_lock();bql_unlock();
            while(!s->returned)SwitchToFiber(s->owner_fiber);
            g_assert(!current_cpu && lqemu_inproc_vcpu_exited());DeleteFiber(s->owner_fiber);s->owner_fiber=NULL;s->owner_exited=true;
        } else if(!s->owner_exited) {
            qemu_sem_post(&s->close_io);qemu_sem_wait(&s->cleanup_ready);s->owner_exited=true;
        }
        bool pending=false;
        for(unsigned i=0;i<s->count;++i) {
            bql_lock();int status=lq_tcg_arm_instance_try_dispose(&s->instances[i]);bql_unlock();
            if(status && status!=-EAGAIN && status!=-EBUSY)return status;
            pending|=status!=0;
        }
        if(pending)return -EAGAIN;
        qemu_sem_post(&s->shutdown_request);qemu_sem_wait(&s->shutdown_ready);if(s->shutdown_status)return s->shutdown_status;
        qemu_thread_join(&s->io);active_service=NULL;
        qemu_sem_destroy(&s->initialized);qemu_sem_destroy(&s->close_io);qemu_sem_destroy(&s->cleanup_ready);
        qemu_sem_destroy(&s->shutdown_request);qemu_sem_destroy(&s->shutdown_ready);
        if(s->converted)runtime_require(!ConvertFiberToThread(),"restore service thread");
    }
    for(unsigned i=0;i<s->count;++i)g_free(s->images[i]);
    g_free(s);*slot=NULL;return 0;
}
