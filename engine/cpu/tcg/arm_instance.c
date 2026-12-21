/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/main-loop.h"
#include "sysemu/cpus.h"
#include "lqemu/rcu-lifecycle.h"
#include "arm_instance.h"
#include "arm_core_chip.h"
#include "arm_map.h"
#include "arm_reset.h"
#include "arm_slice.h"
#include "arm_irq.h"
#include "registers.h"
#include "debug_memory.h"
#include "debug_points.h"
#include "arm_snapshot.h"
#include "arm_restore.h"

struct LqTcgArmInstance {
    LqTcgArmCore *core;
    LqTcgArmCoreConfig config;
    LqCpuHost host;
    LqTcgHostIo io;
    LqTcgArmRunner runner;
    LqTcgArmMap map;
    LqTcgArmMapRetirement map_retirement;
    CPUState *cpu;
    LqTcgArmInstancePhase phase;
    int published;
    bool map_detached;
    bool failed_owner_close;
};

LqTcgArmInstance *lq_tcg_arm_instance_new(Object *parent, const char *name,
    const void *image, size_t size, const LqCpuHost *host, Error **errp)
{
    if (!bql_locked() || !host || !host->mmio_read || !host->mmio_write) {
        error_setg(errp, "ARM instance requires BQL and complete host callbacks");return NULL;
    }
    LqTcgArmCoreConfig config;
    int status=lq_tcg_arm_core_config_image(image,size,&config);
    if (status) {error_setg(errp,"invalid ARM instance descriptor (%d)",status);return NULL;}
    LqTcgArmInstance *instance=g_new0(LqTcgArmInstance,1);
    instance->core=lq_tcg_arm_core_new(parent,name,errp);
    if (!instance->core) {g_free(instance);return NULL;}
    instance->config=config;instance->host=*host;
    return instance;
}
int lq_tcg_arm_instance_realize(LqTcgArmInstance *instance, Error **errp)
{
    if (!instance || !bql_locked()) return -EINVAL;
    if (instance->phase!=LQ_ARM_INSTANCE_FRESH) return -EBUSY;
    int status=lq_tcg_arm_core_realize(instance->core,&instance->config,errp);
    if (!status) {
        instance->cpu=lq_tcg_arm_core_cpu(instance->core);
        instance->phase=LQ_ARM_INSTANCE_REALIZED;
    } else if (lq_tcg_arm_core_realization_started(instance->core)) {
        instance->phase=LQ_ARM_INSTANCE_FAILED;
    }
    return status;
}
int lq_tcg_arm_instance_discard_fresh(LqTcgArmInstance **slot)
{
    if (!slot || !bql_locked()) return -EINVAL;
    LqTcgArmInstance *instance=*slot;if (!instance)return 0;
    if (instance->phase!=LQ_ARM_INSTANCE_FRESH) return -EBUSY;
    int status=lq_tcg_arm_core_discard_unrealized(instance->core);
    if (!status) {g_free(instance);*slot=NULL;}
    return status;
}
int lq_tcg_arm_instance_rollback_empty(LqTcgArmInstance **slot)
{
    if(!slot || !bql_locked())return -EINVAL;
    LqTcgArmInstance *instance=*slot;if(!instance)return 0;
    if(instance->phase!=LQ_ARM_INSTANCE_FAILED || qatomic_load_acquire(&instance->published))return -EBUSY;
    int status=lq_tcg_arm_core_rollback_empty(&instance->core);
    if(!status){g_free(instance);*slot=NULL;}
    return status;
}
int lq_tcg_arm_instance_rollback_unstarted(LqTcgArmInstance **slot)
{
    if(!slot || !bql_locked())return -EINVAL;
    LqTcgArmInstance *instance=*slot;if(!instance)return 0;
    if(instance->phase!=LQ_ARM_INSTANCE_FAILED || qatomic_load_acquire(&instance->published))return -EBUSY;
    int status=lq_tcg_arm_core_rollback_unstarted(&instance->core);
    if(!status){g_free(instance);*slot=NULL;}
    return status;
}
int lq_tcg_arm_instance_rollback_registered(LqTcgArmInstance **slot)
{
    if(!slot || !bql_locked())return -EINVAL;
    LqTcgArmInstance *instance=*slot;if(!instance)return 0;
    if(instance->phase!=LQ_ARM_INSTANCE_FAILED || qatomic_load_acquire(&instance->published))return -EBUSY;
    int status=lq_tcg_arm_core_rollback_registered(&instance->core);
    if(!status){g_free(instance);*slot=NULL;}
    return status;
}
static bool owner(LqTcgArmInstance *instance)
{
    return instance && instance->cpu && current_cpu==instance->cpu &&
           qemu_cpu_is_self(instance->cpu) && !qatomic_read(&instance->cpu->running) && !instance->io.active;
}
int lq_tcg_arm_instance_attach(LqTcgArmInstance *instance)
{
    if (!owner(instance) || !bql_locked())return -EINVAL;
    if (instance->phase!=LQ_ARM_INSTANCE_REALIZED)return -EBUSY;
    if (!lq_tcg_host_io_init(&instance->io,instance->cpu,&instance->host))return -EINVAL;
    int status=lq_tcg_arm_runner_init(&instance->runner,&instance->io);
    if (status)return status;
    status=lq_tcg_arm_map_init(&instance->map,&instance->io);
    if (status) {
        /* The gate is unpublished; no external requester can have entered. */
        g_assert(lq_tcg_exit_gate_close(&instance->runner.exit_gate));
        g_assert(lq_tcg_exit_gate_detach(&instance->runner.exit_gate));
        return status;
    }
    instance->phase=LQ_ARM_INSTANCE_READY;
    qatomic_store_release(&instance->published,1);
    return 0;
}
int lq_tcg_arm_instance_map(LqTcgArmInstance *instance,uint32_t base,uint32_t size,void *host,unsigned access)
{
    if (!owner(instance) || bql_locked())return -EINVAL;
    if (instance->phase!=LQ_ARM_INSTANCE_READY)return -EBUSY;
    bql_lock();int status=lq_tcg_arm_map_add(&instance->map,base,size,host,access);bql_unlock();
    return status;
}
int lq_tcg_arm_instance_run(LqTcgArmInstance *instance,uint64_t limit,
    int (*execute)(CPUState *),LqTcgArmRunResult *output)
{
    if (!instance || instance->phase!=LQ_ARM_INSTANCE_READY)return -EBUSY;
    return lq_tcg_arm_run_slice(&instance->runner,limit,execute,output);
}
int lq_tcg_arm_instance_reset(LqTcgArmInstance *instance,LqReset reset)
{
    if (!owner(instance) || bql_locked())return -EINVAL;
    if (instance->phase!=LQ_ARM_INSTANCE_READY)return -EBUSY;
    bql_lock();int status=lq_tcg_arm_reset(&instance->runner,reset);bql_unlock();return status;
}
uint64_t lq_tcg_arm_instance_cycles(const LqTcgArmInstance *instance)
{
    return instance?instance->io.cycles:0;
}
bool lq_tcg_arm_instance_request_exit(LqTcgArmInstance *instance)
{
    return instance && qatomic_load_acquire(&instance->published) &&
           lq_tcg_arm_runner_request_exit(&instance->runner);
}
static int operation_begin(LqTcgArmInstance *instance)
{
    if(!instance || bql_locked())return -EINVAL;
    if(!owner(instance))return -EPERM;
    if(instance->phase!=LQ_ARM_INSTANCE_READY)return -EBUSY;
    bql_lock();return 0;
}
int lq_tcg_arm_instance_set_irq(LqTcgArmInstance *instance,unsigned line,bool level)
{
    int status=operation_begin(instance);if(status)return status;
    status=lq_tcg_arm_set_irq(instance->cpu,line,level)?0:-EINVAL;
    bql_unlock();return status;
}
int lq_tcg_arm_instance_get_reg(LqTcgArmInstance *instance,unsigned reg,uint64_t *value,unsigned *bits)
{
    int status=operation_begin(instance);if(status)return status;
    status=lq_tcg_gdb_get_le(instance->cpu,reg,value,bits);
    bql_unlock();return status;
}
int lq_tcg_arm_instance_set_reg(LqTcgArmInstance *instance,unsigned reg,uint64_t value)
{
    int status=operation_begin(instance);if(status)return status;
    status=lq_tcg_gdb_set_le(instance->cpu,reg,value);
    bql_unlock();return status;
}
int lq_tcg_arm_instance_debug_access(LqTcgArmInstance *instance,uint32_t address,void *buffer,size_t size,bool write)
{
    int status=operation_begin(instance);if(status)return status;
    status=lq_tcg_arm_debug_memory(instance->cpu,address,buffer,size,write);
    bql_unlock();return status;
}
int lq_tcg_arm_instance_breakpoint(LqTcgArmInstance *instance,uint32_t address,bool on)
{
    int status=operation_begin(instance);if(status)return status;
    status=lq_tcg_breakpoint(instance->cpu,address,on);
    bql_unlock();return status;
}
int lq_tcg_arm_instance_watchpoint(LqTcgArmInstance *instance,uint32_t address,uint32_t size,unsigned access,bool on)
{
    int status=operation_begin(instance);if(status)return status;
    status=lq_tcg_watchpoint(instance->cpu,address,size,access,on);
    bql_unlock();return status;
}
int lq_tcg_arm_instance_invalidate(LqTcgArmInstance *instance,uint32_t address,size_t size)
{
    int status=operation_begin(instance);if(status)return status;
    status=lq_tcg_arm_invalidate(instance->cpu,address,size);
    bql_unlock();return status;
}
int lq_tcg_arm_instance_save(LqTcgArmInstance *instance,void *buffer,size_t size,size_t *needed)
{
    int status=operation_begin(instance);if(status)return status;
    status=lq_tcg_arm_save(&instance->runner,buffer,size,needed);
    bql_unlock();return status;
}
int lq_tcg_arm_instance_load(LqTcgArmInstance *instance,const void *buffer,size_t size)
{
    int status=operation_begin(instance);if(status)return status;
    status=lq_tcg_arm_restore(&instance->runner,buffer,size);
    bql_unlock();return status;
}
int lq_tcg_arm_instance_load_core(LqTcgArmInstance *instance,const void *buffer,size_t size,
    LqTcgPtimerCore *timer,const LqTcgPtimerHost *host)
{
    int status=operation_begin(instance);if(status)return status;
    status=lq_tcg_arm_restore_core(&instance->runner,buffer,size,timer,host);
    bql_unlock();return status;
}
int lq_tcg_arm_instance_close_owner(LqTcgArmInstance *instance)
{
    if (!instance || !bql_locked())return -EINVAL;
    if (instance->phase>=LQ_ARM_INSTANCE_OWNER_CLOSED && instance->phase<=LQ_ARM_INSTANCE_CPU_RELEASED)return 0;
    if (!owner(instance) || (instance->phase!=LQ_ARM_INSTANCE_READY && instance->phase!=LQ_ARM_INSTANCE_CLOSING))return -EBUSY;
    instance->phase=LQ_ARM_INSTANCE_CLOSING;
    if (!lq_tcg_exit_gate_close(&instance->runner.exit_gate))return -EAGAIN;
    if (!instance->map_detached) {
        int status=lq_tcg_arm_map_destroy_tracked(&instance->map,&instance->map_retirement);
        if (status)return status;
        instance->map_detached=true;
    }
    process_queued_cpu_work(instance->cpu);
    int status=instance->failed_owner_close?
        lq_tcg_arm_core_quiesce_failed(instance->core,&instance->runner):
        lq_tcg_arm_core_quiesce_devices(instance->core,&instance->runner);
    if (status)return status;
    status=lq_tcg_arm_core_retire_address_spaces(instance->core);
    if (!status)instance->phase=LQ_ARM_INSTANCE_OWNER_CLOSED;
    return status;
}
int lq_tcg_arm_instance_close_failed_owner(LqTcgArmInstance *instance)
{
    if(!instance || !bql_locked())return -EINVAL;
    if(instance->phase==LQ_ARM_INSTANCE_FAILED) {
        CPUState *cpu=lq_tcg_arm_core_failed_cpu(instance->core);
        if(!cpu || current_cpu!=cpu || !qemu_cpu_is_self(cpu) || cpu->running)return -EPERM;
        instance->cpu=cpu;
        if(!lq_tcg_host_io_init(&instance->io,cpu,&instance->host))return -EINVAL;
        int status=lq_tcg_arm_runner_init(&instance->runner,&instance->io);
        if(status)return status;
        status=lq_tcg_arm_map_init(&instance->map,&instance->io);
        if(status) {
            g_assert(lq_tcg_exit_gate_close(&instance->runner.exit_gate));
            g_assert(lq_tcg_exit_gate_detach(&instance->runner.exit_gate));
            return status;
        }
        instance->failed_owner_close=true;instance->phase=LQ_ARM_INSTANCE_CLOSING;
    }
    if(!instance->failed_owner_close)return -EBUSY;
    return lq_tcg_arm_instance_close_owner(instance);
}
int lq_tcg_arm_instance_prepare_failed(LqTcgArmInstance *instance)
{
    if(!instance || !bql_locked())return -EINVAL;
    if(instance->phase!=LQ_ARM_INSTANCE_FAILED || qatomic_load_acquire(&instance->published))return -EBUSY;
    return lq_tcg_arm_core_prepare_failed(instance->core);
}
int lq_tcg_arm_instance_try_dispose(LqTcgArmInstance **slot)
{
    if (!slot || !bql_locked())return -EINVAL;
    LqTcgArmInstance *instance=*slot;if (!instance)return 0;
    if (current_cpu || !lqemu_inproc_vcpu_exited())return -EBUSY;
    if (instance->phase==LQ_ARM_INSTANCE_OWNER_CLOSED) {
        if (!lq_tcg_arm_core_address_spaces_reclaimed(instance->core))return -EAGAIN;
        int status=lq_tcg_arm_core_retire_cpu(instance->core);if(status)return status;
        instance->phase=LQ_ARM_INSTANCE_CPU_RETIRED;
    }
    if (instance->phase==LQ_ARM_INSTANCE_CPU_RETIRED) {
        if (!lq_tcg_arm_core_cpu_reclaimed(instance->core))return -EAGAIN;
        int status=lq_tcg_arm_core_release_cpu(instance->core);if(status)return status;
        instance->cpu=NULL;instance->phase=LQ_ARM_INSTANCE_CPU_RELEASED;
    }
    if (instance->phase!=LQ_ARM_INSTANCE_CPU_RELEASED)return -EBUSY;
    if (!lq_tcg_arm_map_reclaimed(&instance->map_retirement))return -EAGAIN;
    int status=lq_tcg_arm_core_dispose(&instance->core);if(status)return status;
    g_free(instance);*slot=NULL;return 0;
}
LqTcgArmInstancePhase lq_tcg_arm_instance_phase(const LqTcgArmInstance *instance)
{
    return instance?instance->phase:LQ_ARM_INSTANCE_FAILED;
}
LqTcgArmCore *lq_tcg_arm_instance_core(LqTcgArmInstance *instance)
{
    return instance?instance->core:NULL;
}
