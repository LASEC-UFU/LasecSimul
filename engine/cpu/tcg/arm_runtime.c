/* Own IO/CPU-owner bootstrap for the private Cortex-M4 provider.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu/main-loop.h"
#include "qemu/module.h"
#include "qemu-main.h"
#include "qapi/error.h"
#include "hw/boards.h"
#include "sysemu/sysemu.h"
#include "sysemu/cpus.h"
#include "sysemu/runstate.h"
#include "sysemu/cpu-timers.h"
#include "target/arm/cpu.h"
#include "accel/tcg/tcg-accel-ops.h"
#include "accel/tcg/tcg-accel-ops-icount.h"
#include "exec/exec-all.h"
#include "lasecsimul/lqemu_inproc.h"
#include "lqemu/rcu-lifecycle.h"
#include "lqemu/stop-protocol.h"
#include "arm_runtime.h"
#include "arm_instance.h"
#include "arm_core_chip.h"
#include "runtime_shutdown.h"
#include "runtime_empty.h"
#include "arm_service.h"

#define REQUEST_CLOSED (UINT64_C(1)<<63)
struct LqTcgArmRuntime {
    void *image;size_t size;LqCpuHost host;
    LqTcgArmInstance *instance;
    QemuThread io;
    QemuSemaphore ready,close_io,cleanup_ready,shutdown_request,shutdown_ready;
    void *host_fiber,*owner_fiber;
    unsigned owner;
    int status,shutdown_status;
    uint64_t requests;
    bool started,converted,booted,returned,busy,owner_closed,owner_exited;
};
static LqTcgArmRuntime *active_runtime;
static int runtime_claimed;

/* These operations are part of the lifecycle, not assertion side effects. */
static void runtime_require(int status,const char *operation)
{
    if(status)g_error("LQEMU ARM runtime: %s failed (%d)",operation,status);
}

static void runtime_board(MachineState *machine)
{
    LqTcgArmRuntime *r=active_runtime;g_assert(r);
    Error *error=NULL;
    r->instance=lq_tcg_arm_instance_new(OBJECT(machine),"core",r->image,r->size,&r->host,&error);
    r->status=r->instance?lq_tcg_arm_instance_realize(r->instance,&error):-EINVAL;
    /* Keep the provider's realization reason visible to the embedding host.
     * The numeric status alone is not enough to diagnose descriptor/model
     * mismatches from the checked Core integration. */
    if(error)error_report_err(error);
    if(!r->status)return;
    if(r->instance && lq_tcg_arm_core_failed_cpu(lq_tcg_arm_instance_core(r->instance))) {
        runtime_require(lq_tcg_arm_instance_prepare_failed(r->instance),"prepare failed instance");return;
    }
    while(r->instance) {
        int status=lq_tcg_arm_instance_phase(r->instance)==LQ_ARM_INSTANCE_FRESH?
            lq_tcg_arm_instance_discard_fresh(&r->instance):
            lq_tcg_arm_instance_rollback_registered(&r->instance);
        if(!status)break;
        if(status!=-EBUSY && status!=-EAGAIN)runtime_require(status,"rollback instance");
        bql_unlock();g_usleep(1000);bql_lock();
    }
}
static void runtime_machine_class(ObjectClass *klass,void *opaque)
{
    MachineClass *mc=MACHINE_CLASS(klass);
    mc->desc="LQEMU owned ARM runtime";mc->init=runtime_board;
    mc->max_cpus=1;mc->default_cpus=1;mc->default_ram_size=0;
    mc->default_cpu_type=ARM_CPU_TYPE_NAME("cortex-m4");
}
static void runtime_register_machine(void)
{
    static const TypeInfo info={.name=MACHINE_TYPE_NAME("lqemu-owned-arm"),.parent=TYPE_MACHINE,.class_init=runtime_machine_class};
    type_register_static(&info);
}
type_init(runtime_register_machine)

static void *runtime_io(void *opaque)
{
    LqTcgArmRuntime *r=opaque;
    char words[][48]={"lqemu-runtime","-M","lqemu-owned-arm","-S","-nodefaults","-display","none","-monitor","none","-serial","null","-accel","tcg,thread=single,tb-size=64","-icount","shift=0,align=off,sleep=off"};
    char *argv[G_N_ELEMENTS(words)+1];
    for(unsigned i=0;i<G_N_ELEMENTS(words);++i)argv[i]=words[i];
    argv[G_N_ELEMENTS(words)]=NULL;
    lqemu_rcu_attach_main();qemu_init(G_N_ELEMENTS(words),argv);
    g_assert(bql_locked());
    if(first_cpu){runtime_require(lqemu_inproc_negotiate_stop_protocol()!=2,"negotiate stop protocol");vm_start();}
    bql_unlock();qemu_sem_post(&r->ready);qemu_sem_wait(&r->close_io);bql_lock();
    if(first_cpu) {
        g_assert(lqemu_inproc_vcpu_quiescent());lqemu_inproc_io_cleanup_begin();
        qemu_cleanup(0);qemu_sem_post(&r->cleanup_ready);lqemu_inproc_io_cleanup_done();
    } else {
        runtime_require(lq_tcg_empty_io_cleanup_begin(),"begin empty IO cleanup");qemu_cleanup(0);
        runtime_require(lq_tcg_empty_io_cleanup_done(),"finish empty IO cleanup");qemu_sem_post(&r->cleanup_ready);
    }
    bql_unlock();
    do {
        qemu_sem_wait(&r->shutdown_request);bql_lock();
        LqTcgRuntimeShutdown progress={0};r->shutdown_status=lq_tcg_runtime_shutdown(&progress);
        bql_unlock();qemu_sem_post(&r->shutdown_ready);
    } while(r->shutdown_status);
    lqemu_rcu_detach_current();return NULL;
}
static void runtime_wake(void *opaque){ }
static void WINAPI runtime_fiber(void *opaque)
{
    LqTcgArmRuntime *r=opaque;
    lqemu_inproc_vcpu_main(lqemu_inproc_vcpu_arg());r->returned=true;
    SwitchToFiber(r->host_fiber);abort();
}
int lq_tcg_arm_runtime_exec(CPUState *cpu)
{
    if(lq_tcg_arm_service_active())return lq_tcg_arm_service_exec(cpu);
    LqTcgArmRuntime *r=active_runtime;
    if(!r)return tcg_cpu_exec(cpu);
    /* Only bootstrap/stop drive the native RR fiber. Guest execution belongs
     * to explicit owner callbacks while this loop is parked between pairs. */
    icount_process_data(cpu);bql_lock();
    if(!r->booted) {
        if(!r->status)runtime_require(lq_tcg_arm_instance_attach(r->instance),"attach instance");
        cpu->halted=true;r->booted=true;
    }
    bql_unlock();icount_prepare_for_run(cpu,INT64_MAX);return EXCP_HALTED;
}
int lq_tcg_arm_runtime_new(const void *image,size_t size,const LqCpuHost *host,LqTcgArmRuntime **out)
{
    if(!out || !host || !host->mmio_read || !host->mmio_write)return -EINVAL;
    LqTcgArmCoreConfig config;int status=lq_tcg_arm_core_config_image(image,size,&config);
    if(status)return status;
    if(lq_tcg_runtime_closing())return -EBUSY;
    LqTcgArmRuntime *r=g_try_new0(LqTcgArmRuntime,1);if(!r)return -ENOMEM;
    r->image=g_try_malloc(size);if(!r->image){g_free(r);return -ENOMEM;}
    memcpy(r->image,image,size);r->size=size;r->host=*host;r->requests=REQUEST_CLOSED;*out=r;return 0;
}
int lq_tcg_arm_runtime_start(LqTcgArmRuntime *r)
{
    if(!r || bql_locked())return -EINVAL;
    if(r->started)return -EALREADY;
    if(current_cpu)return -EBUSY;
    if(current_machine || lq_tcg_runtime_closing() || qatomic_cmpxchg(&runtime_claimed,0,1))return -EBUSY;
    r->owner=qemu_get_thread_id();r->converted=!IsThreadAFiber();
    r->host_fiber=r->converted?ConvertThreadToFiberEx(NULL,FIBER_FLAG_FLOAT_SWITCH):GetCurrentFiber();
    if(!r->host_fiber){qatomic_set(&runtime_claimed,0);return -EIO;}
    r->owner_fiber=CreateFiberEx(0,0,FIBER_FLAG_FLOAT_SWITCH,runtime_fiber,r);
    if(!r->owner_fiber) {
        if(r->converted)runtime_require(!ConvertFiberToThread(),"restore caller thread");
        r->host_fiber=NULL;qatomic_set(&runtime_claimed,0);return -ENOMEM;
    }
    qemu_sem_init(&r->ready,0);qemu_sem_init(&r->close_io,0);qemu_sem_init(&r->cleanup_ready,0);
    qemu_sem_init(&r->shutdown_request,0);qemu_sem_init(&r->shutdown_ready,0);
    active_runtime=r;r->started=true;lqemu_rcu_detach_current();
    lqemu_inproc_set_fiber_mode(true);lqemu_inproc_set_host(r->host_fiber,runtime_wake,r);
    qemu_thread_create(&r->io,"lqemu-owned-io",runtime_io,r,QEMU_THREAD_JOINABLE);qemu_sem_wait(&r->ready);
    if(!lqemu_inproc_vcpu_arg()) {
        DeleteFiber(r->owner_fiber);r->owner_fiber=NULL;
        return r->status?r->status:-EIO;
    }
    while(!r->booted)SwitchToFiber(r->owner_fiber);
    if(!r->status)qatomic_store_release(&r->requests,0);
    return r->status;
}
int lq_tcg_arm_runtime_call(LqTcgArmRuntime *r,LqTcgArmRuntimeCall call,void *opaque)
{
    if(!r || !call || bql_locked())return -EINVAL;
    if(r->owner!=qemu_get_thread_id())return -EPERM;
    if(!r->booted || r->status || r->owner_closed || r->busy)return -EBUSY;
    r->busy=true;int status=call(r->instance,opaque);r->busy=false;
    g_assert(!bql_locked());return status;
}
bool lq_tcg_arm_runtime_request_exit(LqTcgArmRuntime *r)
{
    if(!r)return false;
    uint64_t state=qatomic_load_acquire(&r->requests);
    do {
        if((state&REQUEST_CLOSED) || (state&~REQUEST_CLOSED)==REQUEST_CLOSED-1)return false;
        uint64_t old=qatomic_cmpxchg(&r->requests,state,state+1);
        if(old==state)break;
        state=old;
    } while(true);
    bool accepted=r->instance && lq_tcg_arm_instance_request_exit(r->instance);
    qatomic_fetch_sub(&r->requests,1);return accepted;
}
int lq_tcg_arm_runtime_close(LqTcgArmRuntime **slot)
{
    if(!slot || bql_locked())return -EINVAL;
    LqTcgArmRuntime *r=*slot;if(!r)return 0;
    if(r->started && r->owner!=qemu_get_thread_id())return -EPERM;
    if(r->busy)return -EBUSY;
    uint64_t pending=qatomic_fetch_or(&r->requests,REQUEST_CLOSED);
    if(pending&~REQUEST_CLOSED)return -EAGAIN;
    if(r->started) {
        if(r->owner_fiber && !r->owner_closed) {
            bql_lock();int status=r->status?lq_tcg_arm_instance_close_failed_owner(r->instance):lq_tcg_arm_instance_close_owner(r->instance);bql_unlock();
            if(status)return status;
            r->owner_closed=true;lqemu_inproc_vcpu_prepare_stop();
            while(!lqemu_inproc_vcpu_quiescent())SwitchToFiber(r->owner_fiber);
            qemu_sem_post(&r->close_io);qemu_sem_wait(&r->cleanup_ready);
            bql_lock();bql_unlock(); /* IO published done before yielding BQL. */
            while(!r->returned)SwitchToFiber(r->owner_fiber);
            g_assert(lqemu_inproc_vcpu_exited() && !current_cpu);
            DeleteFiber(r->owner_fiber);r->owner_fiber=NULL;r->owner_exited=true;
        } else if(!r->owner_exited) {
            qemu_sem_post(&r->close_io);qemu_sem_wait(&r->cleanup_ready);r->owner_exited=true;
        }
        if(r->instance) {
            bql_lock();int status=lq_tcg_arm_instance_try_dispose(&r->instance);bql_unlock();
            if(status)return status;
        }
        qemu_sem_post(&r->shutdown_request);qemu_sem_wait(&r->shutdown_ready);
        if(r->shutdown_status)return r->shutdown_status;
        qemu_thread_join(&r->io);active_runtime=NULL;
        qemu_sem_destroy(&r->ready);qemu_sem_destroy(&r->close_io);qemu_sem_destroy(&r->cleanup_ready);
        qemu_sem_destroy(&r->shutdown_request);qemu_sem_destroy(&r->shutdown_ready);
        if(r->converted)runtime_require(!ConvertFiberToThread(),"restore caller thread");
    }
    g_free(r->image);g_free(r);*slot=NULL;return 0;
}

#include "arm_service.inc"
