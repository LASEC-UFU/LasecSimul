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
    void *images[2];size_t sizes[2];LqCpuHost host;
    LqTcgXtensaInstance *instances[2];
    unsigned owner,count,closed;
    int status;
    bool attempted,rcu,held,ready,stopped;
};
static LqTcgXtensaRuntime *constructing;
static unsigned claimed;
static void runtime_board(MachineState *machine)
{
    LqTcgXtensaRuntime *r=constructing;g_assert(r);
    for(unsigned i=0;i<r->count;++i){
        char name[24];snprintf(name,sizeof(name),"core-%u",i);Error *error=NULL;
        r->instances[i]=lq_tcg_xtensa_instance_new(OBJECT(machine),name,r->images[i],r->sizes[i],i,&r->host,&error);
        r->status=r->instances[i]?lq_tcg_xtensa_instance_realize(r->instances[i],&error):-EINVAL;
        if(error)error_report_err(error);
        if(r->status)break;
    }
}
static void runtime_class(ObjectClass *klass,void *opaque)
{
    MachineClass *mc=MACHINE_CLASS(klass);mc->desc="LQEMU owned direct Xtensa runtime";mc->init=runtime_board;
    mc->max_cpus=2;mc->default_cpus=1;mc->default_ram_size=0;mc->default_cpu_type=XTENSA_CPU_TYPE_NAME("esp32");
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
    LqCpuCreateInfo core={LQ_CPU_CHECKED_API_VERSION,config.model,image,size};
    LqCpuServiceInfo info={LQ_CPU_SERVICE_API_VERSION,1,&core};
    return lq_tcg_xtensa_runtime_group_new(&info,host,out);
}
int lq_tcg_xtensa_runtime_group_new(const LqCpuServiceInfo *info,const LqCpuHost *host,LqTcgXtensaRuntime **out)
{
    if(!info || !out || !host || !host->mmio_read || !host->mmio_write || info->api_version!=LQ_CPU_SERVICE_API_VERSION || !info->cores || !info->core_count || info->core_count>2)return -EINVAL;
    LqTcgXtensaCoreConfig config[2];
    for(unsigned i=0;i<info->core_count;++i){
        const LqCpuCreateInfo *core=&info->cores[i];
        if(core->api_version!=LQ_CPU_CHECKED_API_VERSION || !core->model)return -EINVAL;
        int status=lq_tcg_xtensa_core_config_image(core->descriptor,core->descriptor_size,i,&config[i]);if(status)return status;
        if(strcmp(core->model,config[i].model))return -ENOTSUP;
        if(i && (strcmp(config[0].model,config[i].model) || config[0].clock_hz!=config[i].clock_hz))return -ENOTSUP;
    }
    LqTcgXtensaRuntime *r=g_try_new0(LqTcgXtensaRuntime,1);if(!r)return -ENOMEM;
    r->count=info->core_count;r->host=*host;
    for(unsigned i=0;i<r->count;++i){
        r->sizes[i]=info->cores[i].descriptor_size;r->images[i]=g_try_malloc(r->sizes[i]);
        if(!r->images[i]){for(unsigned j=0;j<i;++j)g_free(r->images[j]);g_free(r);return -ENOMEM;}
        memcpy(r->images[i],info->cores[i].descriptor,r->sizes[i]);
    }
    *out=r;return 0;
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
    char words[][48]={"lqemu-xtensa","-M","lqemu-owned-xtensa","-smp","1","-S","-nodefaults","-display","none","-monitor","none","-serial","null","-nic","none","-accel","tcg,thread=single","-icount","shift=0,align=off,sleep=off"};
    snprintf(words[4],sizeof(words[4]),"%u",r->count);
    char *argv[G_N_ELEMENTS(words)+1];for(unsigned i=0;i<G_N_ELEMENTS(words);++i)argv[i]=words[i];argv[G_N_ELEMENTS(words)]=NULL;
    constructing=r;qemu_init(G_N_ELEMENTS(words),argv);constructing=NULL;g_assert(bql_locked());bql_unlock();
    if(r->status)return r->status;
    for(unsigned i=0;i<r->count;++i){status=lq_tcg_xtensa_instance_attach(r->instances[i]);if(status)return status;}
    status=lq_tcg_xtensa_instance_native_hold(r->instances[0],true);if(status)return status;r->held=true;
    bql_lock();vm_start();bql_unlock();r->ready=true;return 0;
}
int lq_tcg_xtensa_runtime_instance(LqTcgXtensaRuntime *r,LqTcgXtensaInstance **out)
{return lq_tcg_xtensa_runtime_instance_at(r,0,out);}
int lq_tcg_xtensa_runtime_instance_at(LqTcgXtensaRuntime *r,unsigned index,LqTcgXtensaInstance **out)
{
    if(!r || !out || index>=r->count)return -EINVAL;
    if(r->attempted && r->owner!=qemu_get_thread_id())return -EPERM;
    if(!r->ready)return -EBUSY;
    *out=r->instances[index];return 0;
}
bool lq_tcg_xtensa_runtime_request_exit(LqTcgXtensaRuntime *r)
{return lq_tcg_xtensa_runtime_request_exit_at(r,0);}
bool lq_tcg_xtensa_runtime_request_exit_at(LqTcgXtensaRuntime *r,unsigned index)
{return r && index<r->count && r->instances[index] && lq_tcg_xtensa_instance_request_exit(r->instances[index]);}
int lq_tcg_xtensa_runtime_close(LqTcgXtensaRuntime **slot)
{
    if(!slot || bql_locked() || current_cpu)return -EINVAL;
    LqTcgXtensaRuntime *r=*slot;if(!r)return 0;
    if(r->attempted && r->owner!=qemu_get_thread_id())return -EPERM;
    if(r->held){int status=lq_tcg_xtensa_instance_native_hold(r->instances[0],false);if(status)return status;r->held=false;}
    r->ready=false;
    for(unsigned i=0;i<r->count;++i)if(r->instances[i] && !(r->closed&(1u<<i))) {
        LqTcgXtensaInstancePhase phase=lq_tcg_xtensa_instance_phase(r->instances[i]);
        if(phase==LQ_XTENSA_FRESH){bql_lock();int status=lq_tcg_xtensa_instance_discard_fresh(&r->instances[i]);bql_unlock();if(status)return status;}
        else {
            if(phase==LQ_XTENSA_FAILED || phase==LQ_XTENSA_REALIZED)return -ENOTSUP;
            int status=lq_tcg_xtensa_instance_close_owner(r->instances[i]);if(status)return status;
        }
        r->closed|=1u<<i;
    }
    if(!r->stopped){
        for(unsigned i=0;i<r->count;++i)if(r->instances[i]){int status=lq_tcg_xtensa_instance_stop_owner(r->instances[i]);if(status)return status;break;}
        r->stopped=true;
    }
    for(unsigned i=0;i<r->count;++i)if(r->instances[i]){int status=lq_tcg_xtensa_instance_try_dispose(&r->instances[i]);if(status)return status;}
    if(r->rcu){int status=lq_tcg_xtensa_rcu_release();if(status)return status;r->rcu=false;}
    for(unsigned i=0;i<r->count;++i)g_free(r->images[i]);
    g_free(r);*slot=NULL;return 0;
}
