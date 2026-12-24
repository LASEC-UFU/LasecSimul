/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/main-loop.h"
#include "sysemu/cpus.h"
#include "exec/exec-all.h"
#include "exec/tb-flush.h"
#include "target/xtensa/cpu.h"
#include "xtensa_instance.h"
#include "xtensa_core_chip.h"
#include "xtensa_retire.h"
#include "xtensa_map.h"
#include "registers.h"
#include "debug_points.h"
#ifdef LQEMU_XTENSA_CLOCK_EXPERIMENT
#include "clock_capture.h"
#include "clock_restore.h"
#include "exclusive_idle.h"
#include "clock_idle.h"
#include "target/xtensa/cpu_esp32s3.h"
#include "gdbstub/internals.h"
#include "hw/irq.h"
#endif

struct LqTcgXtensaInstance {
    LqTcgXtensaCore *core;
    LqTcgXtensaCoreConfig config;
    LqCpuHost host;
    CPUState *cpu;
    LqTcgHostIo io;
    LqTcgXtensaRunner runner;
    LqTcgHostMap map;
    LqTcgHostMapReceipt map_receipt;
    LqTcgXtensaInstancePhase phase;
    unsigned owner;
    int published;
    bool map_detached;
#ifdef LQEMU_XTENSA_CLOCK_EXPERIMENT
    CPUXtensaState cold;
    bool epoch_closed,epoch_closing;
#endif
};
static int owner(LqTcgXtensaInstance *in)
{
    if(!in)return -EINVAL;
    if(in->owner!=qemu_get_thread_id())return -EPERM;
    if(bql_locked() || current_cpu)return -EINVAL;
    return 0;
}
LqTcgXtensaInstance *lq_tcg_xtensa_instance_new(Object *parent,const char *name,const void *image,size_t size,unsigned core_id,const LqCpuHost *host,Error **errp)
{
    if(!bql_locked() || current_cpu || !host || !host->mmio_read || !host->mmio_write) {
        error_setg(errp,"Xtensa instance requires constructing owner/BQL and complete host");return NULL;
    }
    LqTcgXtensaCoreConfig config;int status=lq_tcg_xtensa_core_config_image(image,size,core_id,&config);
    if(status){error_setg(errp,"invalid Xtensa instance descriptor (%d)",status);return NULL;}
    LqTcgXtensaInstance *in=g_try_new0(LqTcgXtensaInstance,1);if(!in)return NULL;
    in->core=lq_tcg_xtensa_core_new(parent,name,errp);if(!in->core){g_free(in);return NULL;}
    in->config=config;in->host=*host;in->owner=qemu_get_thread_id();return in;
}
int lq_tcg_xtensa_instance_realize(LqTcgXtensaInstance *in,Error **errp)
{
    if(!in || !bql_locked() || current_cpu)return -EINVAL;
    if(in->owner!=qemu_get_thread_id())return -EPERM;
    if(in->phase!=LQ_XTENSA_FRESH)return -EBUSY;
    int status=lq_tcg_xtensa_core_realize(in->core,&in->config,errp);
    if(!status){in->cpu=lq_tcg_xtensa_core_cpu(in->core);in->phase=LQ_XTENSA_REALIZED;}
    else if(lq_tcg_xtensa_core_realization_started(in->core))in->phase=LQ_XTENSA_FAILED;
    return status;
}
int lq_tcg_xtensa_instance_discard_fresh(LqTcgXtensaInstance **slot)
{
    if(!slot || !bql_locked())return -EINVAL;
    LqTcgXtensaInstance *in=*slot;if(!in)return 0;
    if(in->owner!=qemu_get_thread_id())return -EPERM;
    if(in->phase!=LQ_XTENSA_FRESH)return -EBUSY;
    int status=lq_tcg_xtensa_core_discard_unrealized(in->core);
    if(!status){g_free(in);*slot=NULL;}return status;
}
static int attach(CPUState *cpu,void *opaque)
{
    LqTcgXtensaInstance *in=opaque;
    if(!lq_tcg_xtensa_map_policy_linked() || xtensa_tlb_fill_paddr)return -ENOTSUP;
    if(!lq_tcg_host_io_init(&in->io,cpu,&in->host))return -EINVAL;
    int status=lq_tcg_xtensa_runner_init(&in->runner,&in->io);if(status)return status;
    status=lq_tcg_host_map_init(&in->map,&in->io);
    if(status){bool drained=lq_tcg_exit_gate_close(&in->runner.exit_gate);g_assert(drained && lq_tcg_exit_gate_detach(&in->runner.exit_gate));return status;}
    in->phase=LQ_XTENSA_READY;qatomic_store_release(&in->published,1);return 0;
}
int lq_tcg_xtensa_instance_attach(LqTcgXtensaInstance *in)
{
    int status=owner(in);if(status)return status;
    if(in->phase!=LQ_XTENSA_REALIZED)return -EBUSY;
    status=lq_tcg_xtensa_direct_call(in->cpu,attach,in);
#ifdef LQEMU_XTENSA_CLOCK_EXPERIMENT
    if(!status)in->cold=XTENSA_CPU(in->cpu)->env;
#endif
    return status;
}
typedef struct Call {
    LqTcgXtensaInstance *in;
    unsigned kind,access,reg;
    uint32_t address,size;
    void *buffer;
    size_t length;
    uint64_t value,*output;
    unsigned *bits;
    bool on;
#ifdef LQEMU_XTENSA_CLOCK_EXPERIMENT
    LqCpuClockState *clock;
    LqCpuIdleState *idle_state;
    LqCpuIdleResult *idle;
#endif
} Call;
enum { SERVICE,MAP,RESET,SET_IRQ,GET,SET,DEBUG,INVALIDATE,BREAK,WATCH,HOLD,SYNC,IDLE,CLOCK_GET,IDLE_QUERY };
#ifdef LQEMU_XTENSA_CLOCK_EXPERIMENT
static int clock_sample(CPUState *cpu,Call *call)
{
    LqTcgClockSample sample;int status=lq_tcg_clock_capture(cpu,&sample);if(status)return status;
    if(sample.mode!=LQ_TCG_CLOCK_RATIONAL)return -ENOTSUP;
    LqCpuClockState clock={sample.own.now_ps,sample.own.period_num,sample.own.hz,sample.own.phase,call->in->config.clock_hz};
    if(call->kind==CLOCK_GET){if(!call->clock)return -EINVAL;*call->clock=clock;return 0;}
    if(!call->idle_state)return -EINVAL;
    LqCpuIdleState state={.own=clock,.deadline_ps=LQ_TIME_NEVER};
    state.sleeping=cpu->halted && !cpu->stop && !cpu->stopped && cpu_work_list_empty(cpu) &&
        !qatomic_read(&call->in->runner.exit_requested) && !cpu_has_work(cpu);
    int64_t delta=qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL,QEMU_TIMER_ATTR_ALL);
    if(delta>=0) {
        int64_t absolute,raw;
        if(__builtin_add_overflow(sample.reported_global_ns,delta,&absolute) ||
           __builtin_sub_overflow(absolute,sample.bias_ns,&raw) || raw<0 || raw>=LQ_TIME_NEVER/1000)return -ERANGE;
        state.deadline_ps=raw*1000;
    }
    *call->idle_state=state;return 0;
}
#endif
static int dispatch(CPUState *cpu,void *opaque)
{
    Call *c=opaque;LqTcgXtensaInstance *in=c->in;
    switch(c->kind) {
    case SERVICE:return 0;
    case MAP:return lq_tcg_host_map_add(&in->map,c->address,c->size,c->buffer,c->access);
    case RESET:cpu_reset(cpu);return 0;
    case SET_IRQ:return lq_tcg_xtensa_runner_set_irq(&in->runner,c->reg,c->on);
    case GET:return lq_tcg_gdb_get_le(cpu,c->reg,c->output,c->bits);
    case SET:return lq_tcg_gdb_set_le(cpu,c->reg,c->value);
    case DEBUG:return lq_tcg_host_map_debug(&in->map,c->address,c->buffer,c->length,c->on);
    case INVALIDATE:return lq_tcg_host_map_invalidate(&in->map,c->address,c->length);
    case BREAK:return lq_tcg_breakpoint(cpu,c->address,c->on);
    case WATCH:return lq_tcg_watchpoint(cpu,c->address,c->size,c->access,c->on);
#ifdef LQEMU_XTENSA_CLOCK_EXPERIMENT
    case HOLD:return lq_tcg_clock_hold_native_warp(cpu,c->on);
    case SYNC:{
        int status=CPU_NEXT(first_cpu)?lq_tcg_clock_publish_completed(cpu):lq_tcg_clock_publish_completed_single(cpu);
        if(status==-EAGAIN)status=0; /* active peer bounds the completed frontier */
        if(!status)qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL);
        return status;
    }
    case IDLE:return CPU_NEXT(first_cpu)?lq_tcg_retained_idle(cpu,qatomic_read(&in->runner.exit_requested)!=0,&in->io.cycles,c->value,c->idle):
        lq_tcg_exclusive_idle(cpu,qatomic_read(&in->runner.exit_requested)!=0,&in->io.cycles,c->value,c->idle);
    case CLOCK_GET:case IDLE_QUERY:return clock_sample(cpu,c);
#endif
    }
    return -ENOTSUP;
}
static int invoke(LqTcgXtensaInstance *in,Call *call)
{
    int status=owner(in);if(status)return status;
    if(in->phase!=LQ_XTENSA_READY)return -EBUSY;
#ifdef LQEMU_XTENSA_CLOCK_EXPERIMENT
    if((in->epoch_closed || in->epoch_closing) && call->kind!=HOLD && call->kind!=CLOCK_GET && call->kind!=SYNC)return -EBUSY;
#endif
    call->in=in;return lq_tcg_xtensa_direct_call(in->cpu,dispatch,call);
}
int lq_tcg_xtensa_instance_map(LqTcgXtensaInstance *in,uint32_t base,uint32_t size,void *host,unsigned access)
{Call c={.kind=MAP,.address=base,.size=size,.buffer=host,.access=access};return invoke(in,&c);}
int lq_tcg_xtensa_instance_run(LqTcgXtensaInstance *in,uint64_t budget,LqTcgXtensaRunResult *out)
{
    if(!out)return -EINVAL;
    Call c={.kind=SERVICE};int status=invoke(in,&c);if(status)return status;
    return lq_tcg_xtensa_direct_run(&in->runner,budget,out);
}
int lq_tcg_xtensa_instance_reset(LqTcgXtensaInstance *in,LqReset reset)
{
    if(reset!=LQ_RESET_POWER && reset!=LQ_RESET_SYSTEM)return -ENOTSUP;
    Call c={.kind=RESET};return invoke(in,&c);
}
int lq_tcg_xtensa_instance_set_irq(LqTcgXtensaInstance *in,unsigned line,bool level)
{Call c={.kind=SET_IRQ,.reg=line,.on=level};return invoke(in,&c);}
int lq_tcg_xtensa_instance_get_reg(LqTcgXtensaInstance *in,unsigned reg,uint64_t *value,unsigned *bits)
{Call c={.kind=GET,.reg=reg,.output=value,.bits=bits};return invoke(in,&c);}
int lq_tcg_xtensa_instance_set_reg(LqTcgXtensaInstance *in,unsigned reg,uint64_t value)
{Call c={.kind=SET,.reg=reg,.value=value};return invoke(in,&c);}
int lq_tcg_xtensa_instance_debug(LqTcgXtensaInstance *in,uint32_t address,void *buffer,size_t length,bool write)
{Call c={.kind=DEBUG,.address=address,.buffer=buffer,.length=length,.on=write};return invoke(in,&c);}
int lq_tcg_xtensa_instance_invalidate(LqTcgXtensaInstance *in,uint32_t address,size_t length)
{Call c={.kind=INVALIDATE,.address=address,.length=length};return invoke(in,&c);}
int lq_tcg_xtensa_instance_cycles(LqTcgXtensaInstance *in,uint64_t *out)
{
    int status=owner(in);if(status)return status;
    if(!out)return -EINVAL;
    if(in->phase!=LQ_XTENSA_READY)return -EBUSY;
#ifdef LQEMU_XTENSA_CLOCK_EXPERIMENT
    if(in->epoch_closed || in->epoch_closing)return -EBUSY;
#endif
    *out=in->io.cycles;return 0;
}
int lq_tcg_xtensa_instance_breakpoint(LqTcgXtensaInstance *in,uint32_t address,bool on)
{Call c={.kind=BREAK,.address=address,.on=on};return invoke(in,&c);}
int lq_tcg_xtensa_instance_watchpoint(LqTcgXtensaInstance *in,uint32_t address,uint32_t size,unsigned access,bool on)
{Call c={.kind=WATCH,.address=address,.size=size,.access=access,.on=on};return invoke(in,&c);}
#ifdef LQEMU_XTENSA_CLOCK_EXPERIMENT
int lq_tcg_xtensa_instance_native_hold(LqTcgXtensaInstance *in,bool enter)
{Call c={.kind=HOLD,.on=enter};return invoke(in,&c);}
int lq_tcg_xtensa_instance_native_sync(LqTcgXtensaInstance *in)
{Call c={.kind=SYNC};return invoke(in,&c);}
int lq_tcg_xtensa_instance_native_idle(LqTcgXtensaInstance *in,uint64_t maximum,LqCpuIdleResult *out)
{Call c={.kind=IDLE,.value=maximum,.idle=out};return invoke(in,&c);}
int lq_tcg_xtensa_instance_clock(LqTcgXtensaInstance *in,LqCpuClockState *out)
{Call c={.kind=CLOCK_GET,.clock=out};return invoke(in,&c);}
int lq_tcg_xtensa_instance_idle_query(LqTcgXtensaInstance *in,LqCpuIdleState *out)
{Call c={.kind=IDLE_QUERY,.idle_state=out};return invoke(in,&c);}
#include "xtensa_epoch.inc"
#endif
bool lq_tcg_xtensa_instance_request_exit(LqTcgXtensaInstance *in)
{return in && qatomic_load_acquire(&in->published) && lq_tcg_xtensa_runner_request_exit(&in->runner);}
static int close_owner(CPUState *cpu,void *opaque)
{
    LqTcgXtensaInstance *in=opaque;
    in->phase=LQ_XTENSA_CLOSING;qatomic_store_release(&in->published,0);
    if(!lq_tcg_exit_gate_close(&in->runner.exit_gate))return -EAGAIN;
    if(!in->map_detached) {
        int status=lq_tcg_host_map_close(&in->map,&in->map_receipt);if(status)return status;
        in->map_detached=true;process_queued_cpu_work(cpu);
    }
    int status=lq_tcg_xtensa_core_quiesce(in->core,&in->runner);if(status)return status;
    status=lq_tcg_xtensa_core_retire_as(in->core);
    if(!status)in->phase=LQ_XTENSA_OWNER_CLOSED;
    return status;
}
int lq_tcg_xtensa_instance_close_owner(LqTcgXtensaInstance *in)
{
    int status=owner(in);if(status)return status;
    if(in->phase>=LQ_XTENSA_OWNER_CLOSED && in->phase<=LQ_XTENSA_CPU_RELEASED)return 0;
    if(in->phase!=LQ_XTENSA_READY && in->phase!=LQ_XTENSA_CLOSING)return -EBUSY;
    return lq_tcg_xtensa_direct_call(in->cpu,close_owner,in);
}
static int stop_owner(CPUState *cpu,void *opaque)
{return lq_tcg_xtensa_owner_request_stop();}
int lq_tcg_xtensa_instance_stop_owner(LqTcgXtensaInstance *in)
{
    int status=owner(in);if(status)return status;
    if(lq_tcg_xtensa_owner_retired())return 0;
    if(in->phase!=LQ_XTENSA_OWNER_CLOSED)return -EBUSY;
    return lq_tcg_xtensa_direct_call(in->cpu,stop_owner,NULL);
}
int lq_tcg_xtensa_instance_try_dispose(LqTcgXtensaInstance **slot)
{
    if(!slot)return -EINVAL;
    LqTcgXtensaInstance *in=*slot;if(!in)return 0;
    int status=owner(in);if(status)return status;
    if(!lq_tcg_xtensa_owner_retired())return -EBUSY;
    bql_lock();
    if(in->phase==LQ_XTENSA_OWNER_CLOSED) {
        if(!lq_tcg_xtensa_core_as_reclaimed(in->core)){status=-EAGAIN;goto end;}
        status=lq_tcg_xtensa_core_retire_cpu(in->core);if(status)goto end;
        in->phase=LQ_XTENSA_CPU_RETIRED;
    }
    if(in->phase==LQ_XTENSA_CPU_RETIRED) {
        if(!lq_tcg_xtensa_core_cpu_reclaimed(in->core)){status=-EAGAIN;goto end;}
        status=lq_tcg_xtensa_core_release_cpu(in->core);if(status)goto end;
        in->cpu=NULL;in->phase=LQ_XTENSA_CPU_RELEASED;
    }
    if(in->phase!=LQ_XTENSA_CPU_RELEASED){status=-EBUSY;goto end;}
    if(!lq_tcg_host_map_reclaimed(&in->map_receipt)){status=-EAGAIN;goto end;}
    status=lq_tcg_xtensa_core_dispose(&in->core);if(status)goto end;
    g_free(in);*slot=NULL;
end:bql_unlock();return status;
}
LqTcgXtensaInstancePhase lq_tcg_xtensa_instance_phase(const LqTcgXtensaInstance *in)
{return in?in->phase:LQ_XTENSA_FAILED;}
LqTcgXtensaCore *lq_tcg_xtensa_instance_core(LqTcgXtensaInstance *in)
{return in?in->core:NULL;}
