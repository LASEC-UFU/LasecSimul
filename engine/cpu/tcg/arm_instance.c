/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include <math.h>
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
#include "clock_idle.h"
#include "clock_restore.h"
#include "clock_frequency.h"
#include "hw/clock.h"
#include "exec/breakpoint.h"
#include "arm_session.h"
#include "arm_service.h"
#include "io_admission.h"
#include "arm_io_admission.h"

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
    LqTcgArmSession *session;
    LqCpuIoAdmissionState admission;
};

#define SESSION_CLOSED (UINT64_C(1)<<63)
struct LqTcgArmSession {
    LqTcgArmInstance *instance;
    uint64_t requests;
    unsigned owner;
    bool closing,closed;
};
static __thread LqTcgArmSession *session_call_active;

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
static bool owner(const LqTcgArmInstance *instance)
{
    return instance && instance->cpu && current_cpu==instance->cpu &&
           qemu_cpu_is_self(instance->cpu) && !qatomic_read(&instance->cpu->running) && !instance->io.active;
}
int lq_tcg_arm_instance_attach(LqTcgArmInstance *instance)
{
    if (!owner(instance) || !bql_locked())return -EINVAL;
    if (instance->phase!=LQ_ARM_INSTANCE_REALIZED)return -EBUSY;
    if (!lq_tcg_host_io_init(&instance->io,instance->cpu,&instance->host))return -EINVAL;
    int status=lq_tcg_io_admission_init(&instance->admission);if(status)return status;
    status=lq_tcg_arm_runner_init(&instance->runner,&instance->io);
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
    if(!(instance->admission.flags&LQ_CPU_IO_ADMISSION_ENABLED))return lq_tcg_arm_run_slice(&instance->runner,limit,execute,output);
    LqCpuIoAdmissionState previous=instance->admission;LqTcgIoAdmissionScope scope;
    int status=lq_tcg_io_admission_enter(&scope,&instance->io,&instance->admission);if(status)return status;
    status=lq_tcg_arm_run_slice(&instance->runner,limit,execute,output);
    lq_tcg_io_admission_leave(&scope);
    if(status<0)instance->admission=previous;
    return status;
}
int lq_tcg_arm_instance_reset(LqTcgArmInstance *instance,LqReset reset)
{
    if (!owner(instance) || bql_locked())return -EINVAL;
    if (instance->phase!=LQ_ARM_INSTANCE_READY)return -EBUSY;
    if(reset!=LQ_RESET_POWER && reset!=LQ_RESET_SYSTEM)return -EINVAL;
    bql_lock();int status=lq_tcg_io_admission_init(&instance->admission);
    if(!status)status=lq_tcg_arm_reset(&instance->runner,reset);
    bql_unlock();return status;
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
    status=strcmp(instance->config.model,"cortex-m4f") ? -ENOTSUP : lq_tcg_arm_save(&instance->runner,buffer,size,needed);
    bql_unlock();return status;
}
int lq_tcg_arm_instance_load(LqTcgArmInstance *instance,const void *buffer,size_t size)
{
    int status=operation_begin(instance);if(status)return status;
    status=strcmp(instance->config.model,"cortex-m4f") ? -ENOTSUP : lq_tcg_arm_restore(&instance->runner,buffer,size);
    bql_unlock();return status;
}
int lq_tcg_arm_instance_load_core(LqTcgArmInstance *instance,const void *buffer,size_t size,
    LqTcgPtimerCore *timer,const LqTcgPtimerHost *host)
{
    int status=operation_begin(instance);if(status)return status;
    status=strcmp(instance->config.model,"cortex-m4f") ? -ENOTSUP : lq_tcg_arm_restore_core(&instance->runner,buffer,size,timer,host);
    bql_unlock();return status;
}
int lq_tcg_arm_instance_native_hold(LqTcgArmInstance *instance,bool enter)
{
    int status=operation_begin(instance);if(status)return status;
    status=lq_tcg_clock_hold_native_warp(instance->cpu,enter);
    bql_unlock();return status;
}
int lq_tcg_arm_instance_native_sync(LqTcgArmInstance *instance)
{
    int status=operation_begin(instance);if(status)return status;
    status=lq_tcg_clock_publish_completed_single(instance->cpu);
    if(!status)qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL);
    bql_unlock();return status;
}
static int frequency_locked(LqTcgArmInstance *instance,uint64_t hz,bool change,LqClock *out,uint64_t *physical)
{
    if(first_cpu!=instance->cpu || CPU_NEXT(instance->cpu))return -ENOTSUP;
    /* A service borrows the warp hold only for this completed transaction.
     * Binding close must never inherit the exclusive engine's lifetime hold. */
    const bool scoped=change && !lq_tcg_clock_warp_held() && lq_tcg_arm_service_as_owner(instance->cpu);
    int status=scoped?lq_tcg_clock_hold_native_warp(instance->cpu,true):0;
    if(status)return status;
    LqTcgClockSample sample;LqClock next;
    if(!status)status=lq_tcg_clock_capture(instance->cpu,&sample);
    if(!status && sample.mode!=LQ_TCG_CLOCK_RATIONAL)status=-ENOTSUP;
    if(!status && change && lq_clock_compare(&sample.own,&sample.global))status=-EAGAIN;
    if(!status && change)status=lq_tcg_clock_frequency(instance->cpu,hz,false,&next);
    if(!status && change){
        status=lq_tcg_clock_frequency(instance->cpu,hz,true,&next);
        if(!status){clock_update_hz(lq_tcg_arm_core_clock(instance->core),hz);instance->config.clock_hz=hz;}
    }
    if(!status){*out=change?next:sample.own;*physical=instance->config.clock_hz;}
    if(scoped){int released=lq_tcg_clock_hold_native_warp(instance->cpu,false);g_assert(!released);}
    return status;
}
int lq_tcg_arm_instance_frequency(LqTcgArmInstance *instance,uint64_t hz,bool change,LqClock *out,uint64_t *physical)
{
    if(!out || !physical)return -EINVAL;
    int status=operation_begin(instance);if(status)return status;
    status=frequency_locked(instance,hz,change,out,physical);
    bql_unlock();return status;
}
uint64_t lq_tcg_arm_instance_clock_hz(const LqTcgArmInstance *instance)
{g_assert(bql_locked() && owner(instance));return instance->config.clock_hz;}
int lq_tcg_arm_instance_restore_service_clock(LqTcgArmInstance *instance,uint64_t hz)
{
    if(!instance || !bql_locked() || !owner(instance) ||
       instance->phase!=LQ_ARM_INSTANCE_DORMANT || !lq_tcg_arm_service_as_owner(instance->cpu))return -EBUSY;
    if(instance->config.clock_hz==hz)return 0;
    LqClock clock;uint64_t physical;
    return frequency_locked(instance,hz,true,&clock,&physical);
}
int lq_tcg_arm_instance_idle_query(LqTcgArmInstance *instance,LqCpuIdleState *out)
{
    if(!out)return -EINVAL;
    int status=operation_begin(instance);if(status)return status;
    CPUState *cpu=instance->cpu;LqTcgClockSample sample;LqCpuIdleState state={0};
    /* A service query observes this owner's clock and the shared earliest
     * deadline; it neither advances a peer nor dispatches native timers. */
    if((first_cpu!=cpu || CPU_NEXT(cpu)) && !lq_tcg_arm_service_as_owner(cpu))status=-ENOTSUP;
    else status=lq_tcg_clock_capture(cpu,&sample);
    if(!status && sample.mode!=LQ_TCG_CLOCK_RATIONAL)status=-ENOTSUP;
    if(!status) {
        state.own=(LqCpuClockState){sample.own.now_ps,sample.own.period_num,sample.own.hz,sample.own.phase,instance->config.clock_hz};
        state.deadline_ps=LQ_TIME_NEVER;
        state.sleeping=cpu->halted && !cpu->stop && !cpu->stopped && cpu_work_list_empty(cpu) &&
            !qatomic_read(&instance->runner.exit_requested) && !cpu_has_work(cpu);
        const int64_t delta=qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL,QEMU_TIMER_ATTR_ALL);
        if(delta>=0) {
            int64_t absolute,raw;
            if(__builtin_add_overflow(sample.reported_global_ns,delta,&absolute) ||
               __builtin_sub_overflow(absolute,sample.bias_ns,&raw) || raw<0 || raw>=LQ_TIME_NEVER/1000)status=-ERANGE;
            else state.deadline_ps=raw*1000;
        }
    }
    bql_unlock();if(!status)*out=state;return status;
}
static int native_idle_locked(LqTcgArmInstance *instance,uint64_t maximum,uint64_t *elapsed,bool *wake,bool service)
{
    CPUState *cpu=instance->cpu;
    LqTcgClockSample sample;
    if(service) {
        if(!lq_tcg_arm_service_as_owner(cpu))return -ENOTSUP;
        int status=lq_tcg_clock_capture(cpu,&sample);if(status)return status;
        if(sample.mode!=LQ_TCG_CLOCK_RATIONAL)return -ENOTSUP;
    }else if(first_cpu!=cpu || CPU_NEXT(cpu))return -ENOTSUP;
    if(!cpu->halted || cpu->stop || cpu->stopped || !cpu_work_list_empty(cpu))return -EAGAIN;
    /* A timer rearm leaves an internal TB-exit kick after WFI. It is not
     * runnable architectural work or a host stop. The owned request gate
     * distinguishes an actual host exit request from that stale kick. */
    if(qatomic_read(&instance->runner.exit_requested))return -EAGAIN;
    if(cpu_has_work(cpu)){*elapsed=0;*wake=true;return 0;}
    if(!maximum){*elapsed=0;*wake=false;return 0;}
    int status=service?0:lq_tcg_clock_capture(cpu,&sample);if(status)return status;
    LqClock before=sample.own;
    if(sample.mode==LQ_TCG_CLOCK_LEGACY) {
        double ps=sample.legacy_own_ns*1000.0,period=sample.legacy_period_ps;
        if(!isfinite(ps) || ps<0 || ps>=(double)LQ_TIME_NEVER ||
           period<1 || period>1e15 || floor(period)!=period || floor(ps)!=ps ||
           (double)(int64_t)ps/1000.0!=sample.legacy_own_ns ||
           !lq_clock_init_ratio(&before,(int64_t)ps,(uint64_t)period,1))return -ENOTSUP;
    }
    if(maximum>UINT64_MAX-instance->io.cycles)return -ERANGE;
    LqClock after=before;
    if(!lq_clock_advance(&after,maximum))return -ERANGE;
    /* A caller quantum ends at the exact cycle boundary, including phase.
     * Its ceiling is AFTER that boundary and could demand another cycle. */
    LqTime edge=after.now_ps;
    int64_t delta=qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL,QEMU_TIMER_ATTR_ALL);
    bool native=false;
    if(delta>=0) {
        int64_t absolute,raw;
        if(__builtin_add_overflow(sample.reported_global_ns,delta,&absolute) ||
           __builtin_sub_overflow(absolute,sample.bias_ns,&raw) || raw<0 || raw>=LQ_TIME_NEVER/1000)return -ERANGE;
        if(raw*1000<=edge) {
            edge=raw*1000;after=before;
            if(!lq_clock_advance(&after,lq_clock_cycles_to(&before,edge)))return -ERANGE;
            native=true;
        }
    }
    uint64_t cycles=lq_clock_cycles_to(&before,edge);
    if(cycles>maximum)return -ERANGE;
    status=service?lq_tcg_clock_idle_retained(cpu,&before,&after,edge,true,native):
        native?lq_tcg_clock_idle_native(cpu,&before,&after,edge,true):lq_tcg_clock_idle(cpu,&before,&after,edge,true);
    if(status)return status;
    instance->io.cycles+=cycles;
    if(!native && (!service || (first_cpu==cpu && !CPU_NEXT(cpu)))) {
        /* No native callback lies in the sub-ps tail. Complete that phase
         * before publication; the unchanged single-CPU context was checked
         * under this same BQL before the idle transaction. A one-core service
         * needs the same publication: its zero-grant run deliberately does
         * not use the exclusive engine's sync, and CLOCK_SET requires exact
         * own/global equality. A cohort still retains its peer frontier. */
        int published=lq_tcg_clock_publish_completed_single(cpu);
        if(published)g_error("ARM native idle completion invariant (%d)",published);
    }
    qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL);
    *elapsed=cycles;*wake=cpu_has_work(cpu);return 0;
}
int lq_tcg_arm_instance_native_idle(LqTcgArmInstance *instance,uint64_t maximum,uint64_t *elapsed,bool *wake)
{
    if(!elapsed || !wake)return -EINVAL;
    int status=operation_begin(instance);if(status)return status;
    status=native_idle_locked(instance,maximum,elapsed,wake,false);
    bql_unlock();return status;
}
int lq_tcg_arm_instance_service_idle(LqTcgArmInstance *instance,uint64_t maximum,uint64_t *elapsed,bool *wake)
{
    if(!elapsed || !wake)return -EINVAL;
    int status=operation_begin(instance);if(status)return status;
    status=native_idle_locked(instance,maximum,elapsed,wake,true);
    bql_unlock();return status;
}
int lq_tcg_arm_instance_close_owner(LqTcgArmInstance *instance)
{
    if (!instance || !bql_locked())return -EINVAL;
    if(instance->session)return -EBUSY;
    if(instance->phase==LQ_ARM_INSTANCE_DORMANT) {
        if(!owner(instance))return -EPERM;
        /* No published callers or mappings remain. Initialize an empty,
         * unpublished binding solely for the existing terminal protocol. */
        int status=lq_tcg_arm_runner_init(&instance->runner,&instance->io);
        if(status)return status;
        status=lq_tcg_arm_map_init(&instance->map,&instance->io);
        if(status) {
            bool drained=lq_tcg_exit_gate_close(&instance->runner.exit_gate);
            bool detached=drained && lq_tcg_exit_gate_detach(&instance->runner.exit_gate);
            g_assert(detached);return status;
        }
        instance->map_retirement=(LqTcgArmMapRetirement){0};
        instance->map_detached=false;instance->phase=LQ_ARM_INSTANCE_READY;
    }
    if (instance->phase>=LQ_ARM_INSTANCE_OWNER_CLOSED && instance->phase<=LQ_ARM_INSTANCE_CPU_RELEASED)return 0;
    if (!owner(instance) || (instance->phase!=LQ_ARM_INSTANCE_READY && instance->phase!=LQ_ARM_INSTANCE_CLOSING))return -EBUSY;
    instance->phase=LQ_ARM_INSTANCE_CLOSING;instance->admission=(LqCpuIoAdmissionState){0};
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

static int session_select(LqTcgArmInstance *instance,CPUState **previous)
{
    if(!instance || !instance->cpu || bql_locked())return -EINVAL;
    if(session_call_active)return -EBUSY;
    if(!qemu_cpu_is_self(instance->cpu))return -EPERM;
    if(instance->cpu->running || instance->io.active || (current_cpu && current_cpu->running))return -EBUSY;
    *previous=current_cpu;current_cpu=instance->cpu;return 0;
}
static int session_park(LqTcgArmInstance *instance)
{
    if(!owner(instance) || bql_locked())return -EPERM;
    if(instance->phase==LQ_ARM_INSTANCE_DORMANT)return 0;
    if(instance->phase!=LQ_ARM_INSTANCE_READY && instance->phase!=LQ_ARM_INSTANCE_SESSION_DRAINING)return -EBUSY;
    bql_lock();
    if(lq_tcg_clock_warp_held()){bql_unlock();return -EBUSY;}
    instance->phase=LQ_ARM_INSTANCE_SESSION_DRAINING;instance->admission=(LqCpuIoAdmissionState){0};
    qatomic_store_release(&instance->published,0);
    if(!lq_tcg_exit_gate_close(&instance->runner.exit_gate)){bql_unlock();return -EAGAIN;}
    if(!instance->map_detached) {
        for(unsigned i=0;i<instance->config.external_irqs;++i)
            if(!lq_tcg_arm_set_irq(instance->cpu,i,false)){bql_unlock();return -ENOTSUP;}
        int status=lq_tcg_arm_reset(&instance->runner,LQ_RESET_POWER);
        if(status){bql_unlock();return status;}
        /* A draining/dormant binding has no runnable firmware. CPU reset
         * alone leaves it on the native timeline and can freeze a sleeping
         * peer after cancellation. A new binding's explicit reset reactivates. */
        instance->cpu->halted=true;
        CPUBreakpoint *bp;CPUWatchpoint *wp;
        while((bp=QTAILQ_FIRST(&instance->cpu->breakpoints)))cpu_breakpoint_remove_by_ref(instance->cpu,bp);
        while((wp=QTAILQ_FIRST(&instance->cpu->watchpoints)))cpu_watchpoint_remove_by_ref(instance->cpu,wp);
        instance->cpu->watchpoint_hit=NULL;cpu_single_step(instance->cpu,0);
        status=lq_tcg_arm_map_destroy_tracked(&instance->map,&instance->map_retirement);
        if(status){bql_unlock();return status;}
        instance->map_detached=true;process_queued_cpu_work(instance->cpu);
    }
    if(!lq_tcg_arm_map_reclaimed(&instance->map_retirement)){bql_unlock();return -EAGAIN;}
    if(!lq_tcg_exit_gate_detach(&instance->runner.exit_gate)){bql_unlock();return -EBUSY;}
    instance->host=(LqCpuHost){0};instance->io.host=(LqCpuHost){0};
    instance->phase=LQ_ARM_INSTANCE_DORMANT;bql_unlock();return 0;
}
int lq_tcg_arm_session_prepare(LqTcgArmInstance *instance)
{
    if(!instance || instance->session)return -EBUSY;
    CPUState *previous;int status=session_select(instance,&previous);if(status)return status;
    status=session_park(instance);current_cpu=previous;return status;
}
int lq_tcg_arm_session_open(LqTcgArmInstance *instance,const LqCpuHost *host,LqTcgArmSession **out)
{
    if(!out || !host || !host->mmio_read || !host->mmio_write)return -EINVAL;
    CPUState *previous;int status=session_select(instance,&previous);if(status)return status;
    if(instance->phase!=LQ_ARM_INSTANCE_DORMANT || instance->session) {current_cpu=previous;return -EBUSY;}
    LqTcgArmSession *session=g_try_new0(LqTcgArmSession,1);
    if(!session){current_cpu=previous;return -ENOMEM;}
    bql_lock();
    status=lq_tcg_io_admission_init(&instance->admission);
    if(status){bql_unlock();g_free(session);current_cpu=previous;return status;}
    if(!lq_tcg_host_io_init(&instance->io,instance->cpu,host))status=-EINVAL;
    else status=lq_tcg_arm_runner_init(&instance->runner,&instance->io);
    if(!status)status=lq_tcg_arm_map_init(&instance->map,&instance->io);
    if(status) {
        bool drained=lq_tcg_exit_gate_close(&instance->runner.exit_gate);
        bool detached=drained && lq_tcg_exit_gate_detach(&instance->runner.exit_gate);
        g_assert(detached);
        instance->io.host=(LqCpuHost){0};bql_unlock();g_free(session);current_cpu=previous;return status;
    }
    instance->map_retirement=(LqTcgArmMapRetirement){0};instance->map_detached=false;
    instance->host=*host;instance->session=session;instance->phase=LQ_ARM_INSTANCE_READY;
    session->instance=instance;session->owner=qemu_get_thread_id();
    qatomic_store_release(&instance->published,1);bql_unlock();current_cpu=previous;*out=session;return 0;
}
int lq_tcg_arm_session_call(LqTcgArmSession *session,LqTcgArmSessionCall call,void *opaque)
{
    if(!session || !call || bql_locked())return -EINVAL;
    if(session->owner!=qemu_get_thread_id())return -EPERM;
    if(session_call_active)return -EBUSY;
    if(session->closing || session->closed || !session->instance)return -EBUSY;
    CPUState *previous;int status=session_select(session->instance,&previous);if(status)return status;
    session_call_active=session;status=call(session->instance,opaque);session_call_active=NULL;
    g_assert(!bql_locked());current_cpu=previous;return status;
}
bool lq_tcg_arm_session_request_exit(LqTcgArmSession *session)
{
    if(!session)return false;
    uint64_t state=qatomic_load_acquire(&session->requests);
    for(;;) {
        if((state&SESSION_CLOSED) || state==SESSION_CLOSED-1)return false;
        uint64_t old=qatomic_cmpxchg(&session->requests,state,state+1);
        if(old==state)break;
        state=old;
    }
    bool accepted=lq_tcg_arm_instance_request_exit(session->instance);
    qatomic_fetch_sub(&session->requests,1);return accepted;
}
int lq_tcg_arm_session_close(LqTcgArmSession *session)
{
    if(!session || bql_locked())return -EINVAL;
    if(session->owner!=qemu_get_thread_id())return -EPERM;
    if(session_call_active)return -EBUSY;
    if(session->closed)return 0;
    if(!session->closing) {
        CPUState *previous;int preflight=session_select(session->instance,&previous);
        if(preflight)return preflight;
        bql_lock();bool held=lq_tcg_clock_warp_held();bql_unlock();current_cpu=previous;
        /* A refusal before admission closes must leave the session usable
         * so its owner can release a clock hold and retry normally. */
        if(held)return -EBUSY;
    }
    session->closing=true;
    uint64_t pending=qatomic_fetch_or(&session->requests,SESSION_CLOSED);
    if(pending&~SESSION_CLOSED)return -EAGAIN;
    LqTcgArmInstance *instance=session->instance;
    CPUState *previous;int status=session_select(instance,&previous);if(status)return status;
    status=session_park(instance);current_cpu=previous;if(status)return status;
    instance->session=NULL;session->instance=NULL;session->closed=true;return 0;
}
int lq_tcg_arm_session_release(LqTcgArmSession **slot)
{
    if(!slot || bql_locked())return -EINVAL;
    LqTcgArmSession *session=*slot;if(!session)return 0;
    if(session->owner!=qemu_get_thread_id())return -EPERM;
    if(!session->closed || qatomic_load_acquire(&session->requests)!=SESSION_CLOSED)return -EBUSY;
    g_free(session);*slot=NULL;return 0;
}

int lq_tcg_arm_io_admission_get(LqTcgArmInstance *instance,LqCpuIoAdmissionState *out)
{
    if(!out)return -EINVAL;
    int status=operation_begin(instance);if(status)return status;
    *out=instance->admission;bql_unlock();return 0;
}
int lq_tcg_arm_io_admission_configure(LqTcgArmInstance *instance,const LqCpuIoAdmissionConfig *config,LqCpuIoAdmissionState *out)
{
    if(!config || !out)return -EINVAL;
    int status=operation_begin(instance);if(status)return status;
    status=lq_tcg_io_admission_configure(&instance->admission,config,out);
    bql_unlock();return status;
}
bool lq_tcg_arm_io_admission_enabled(LqTcgArmInstance *instance)
{return instance && (instance->admission.flags&LQ_CPU_IO_ADMISSION_ENABLED);}
