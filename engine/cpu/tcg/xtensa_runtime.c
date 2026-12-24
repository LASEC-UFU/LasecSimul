/* Explicit in-process boot on the embedding owner; no CPU/IO loop thread.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu/main-loop.h"
#include "qemu/module.h"
#include "qemu-main.h"
#include "qapi/error.h"
#include "hw/boards.h"
#include "sysemu/sysemu.h"
#include "sysemu/runstate.h"
#include "target/xtensa/cpu.h"
#include "xtensa_runtime.h"
#include "xtensa_core_chip.h"

struct LqTcgXtensaRuntime {
    void *image;size_t size;LqCpuHost host;
    LqTcgXtensaInstance *instance;
    unsigned owner;
    int status;
    bool attempted,rcu,held,ready;
};
static LqTcgXtensaRuntime *constructing;
static unsigned claimed;
static void runtime_board(MachineState *machine)
{
    LqTcgXtensaRuntime *r=constructing;g_assert(r);
    Error *error=NULL;r->instance=lq_tcg_xtensa_instance_new(OBJECT(machine),"core",r->image,r->size,0,&r->host,&error);
    r->status=r->instance?lq_tcg_xtensa_instance_realize(r->instance,&error):-EINVAL;
    if(error){error_report_err(error);}
}
static void runtime_class(ObjectClass *klass,void *opaque)
{
    MachineClass *mc=MACHINE_CLASS(klass);mc->desc="LQEMU owned direct Xtensa runtime";mc->init=runtime_board;
    mc->max_cpus=mc->default_cpus=1;mc->default_ram_size=0;mc->default_cpu_type=XTENSA_CPU_TYPE_NAME("esp32");
}
static void register_runtime(void)
{
    static const TypeInfo type={.name=MACHINE_TYPE_NAME("lqemu-owned-xtensa"),.parent=TYPE_MACHINE,.class_init=runtime_class};
    type_register_static(&type);
}
type_init(register_runtime)
/* QEMU's ordinary executable main is replaced by these private DLL symbols. */
int qemu_default_main(void){return 0;}
int (*qemu_main)(void)=qemu_default_main;
static int pin_module(void)
{
#ifdef _WIN32
    HMODULE module=NULL;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
                          (LPCWSTR)(uintptr_t)&lq_tcg_xtensa_runtime_start,&module))return -EIO;
    return 0;
#else
    return -ENOTSUP;
#endif
}
int lq_tcg_xtensa_runtime_new(const void *image,size_t size,const LqCpuHost *host,LqTcgXtensaRuntime **out)
{
    if(!out || !host || !host->mmio_read || !host->mmio_write)return -EINVAL;
    LqTcgXtensaCoreConfig config;int status=lq_tcg_xtensa_core_config_image(image,size,0,&config);if(status)return status;
    LqTcgXtensaRuntime *r=g_try_new0(LqTcgXtensaRuntime,1);if(!r)return -ENOMEM;
    r->image=g_try_malloc(size);if(!r->image){g_free(r);return -ENOMEM;}
    memcpy(r->image,image,size);r->size=size;r->host=*host;*out=r;return 0;
}
int lq_tcg_xtensa_runtime_start(LqTcgXtensaRuntime *r)
{
    if(!r || bql_locked() || current_cpu)return -EINVAL;
    if(r->attempted)return -EALREADY;
    r->attempted=true;r->owner=qemu_get_thread_id();
    if(current_machine || qatomic_cmpxchg(&claimed,0,1))return -EBUSY;
    int status=pin_module();if(status)return status;
    status=lq_tcg_xtensa_rcu_start();if(status)return status;r->rcu=true;
    status=lq_tcg_xtensa_direct_enable();if(status)return status;
    char words[][48]={"lqemu-xtensa","-M","lqemu-owned-xtensa","-S","-nodefaults","-display","none","-monitor","none","-serial","null","-nic","none","-accel","tcg,thread=single","-icount","shift=0,align=off,sleep=off"};
    char *argv[G_N_ELEMENTS(words)+1];for(unsigned i=0;i<G_N_ELEMENTS(words);++i)argv[i]=words[i];argv[G_N_ELEMENTS(words)]=NULL;
    constructing=r;qemu_init(G_N_ELEMENTS(words),argv);constructing=NULL;g_assert(bql_locked());bql_unlock();
    if(r->status)return r->status;
    status=lq_tcg_xtensa_instance_attach(r->instance);if(status)return status;
    status=lq_tcg_xtensa_instance_native_hold(r->instance,true);if(status)return status;r->held=true;
    bql_lock();vm_start();bql_unlock();r->ready=true;return 0;
}
int lq_tcg_xtensa_runtime_instance(LqTcgXtensaRuntime *r,LqTcgXtensaInstance **out)
{
    if(!r || !out)return -EINVAL;
    if(r->attempted && r->owner!=qemu_get_thread_id())return -EPERM;
    if(!r->ready)return -EBUSY;
    *out=r->instance;return 0;
}
bool lq_tcg_xtensa_runtime_request_exit(LqTcgXtensaRuntime *r)
{return r && r->instance && lq_tcg_xtensa_instance_request_exit(r->instance);}
int lq_tcg_xtensa_runtime_close(LqTcgXtensaRuntime **slot)
{
    if(!slot || bql_locked() || current_cpu)return -EINVAL;
    LqTcgXtensaRuntime *r=*slot;if(!r)return 0;
    if(r->attempted && r->owner!=qemu_get_thread_id())return -EPERM;
    if(r->held){int status=lq_tcg_xtensa_instance_native_hold(r->instance,false);if(status)return status;r->held=false;}
    r->ready=false;
    if(r->instance) {
        LqTcgXtensaInstancePhase phase=lq_tcg_xtensa_instance_phase(r->instance);
        if(phase==LQ_XTENSA_FRESH){bql_lock();int status=lq_tcg_xtensa_instance_discard_fresh(&r->instance);bql_unlock();if(status)return status;}
        else {
            if(phase==LQ_XTENSA_FAILED || phase==LQ_XTENSA_REALIZED)return -ENOTSUP;
            int status=lq_tcg_xtensa_instance_close_owner(r->instance);if(status)return status;
            status=lq_tcg_xtensa_instance_stop_owner(r->instance);if(status)return status;
            status=lq_tcg_xtensa_instance_try_dispose(&r->instance);if(status)return status;
        }
    }
    if(r->rcu){int status=lq_tcg_xtensa_rcu_release();if(status)return status;r->rcu=false;}
    g_free(r->image);g_free(r);*slot=NULL;return 0;
}
