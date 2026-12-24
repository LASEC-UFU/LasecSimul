/* Retained-core firmware boundaries; included only in the rational profile.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "exec/breakpoint.h"
#include "qemu/timer.h"
static void epoch_debug_clear(CPUState *cpu)
{
    CPUXtensaState *env=&XTENSA_CPU(cpu)->env;
    cpu->watchpoint_hit=NULL;
    memset(env->cpu_breakpoint,0,sizeof(env->cpu_breakpoint));
    memset(env->cpu_watchpoint,0,sizeof(env->cpu_watchpoint));
    CPUBreakpoint *bp;CPUWatchpoint *wp;
    while((bp=QTAILQ_FIRST(&cpu->breakpoints)))cpu_breakpoint_remove_by_ref(cpu,bp);
    while((wp=QTAILQ_FIRST(&cpu->watchpoints)))cpu_watchpoint_remove_by_ref(cpu,wp);
    cpu_single_step(cpu,0);
}
static void epoch_cancel(CPUState *cpu)
{
    CPUXtensaState *env=&XTENSA_CPU(cpu)->env;
    for(unsigned i=0;i<env->config->nextint;++i)qemu_set_irq(env->ext_irq_inputs[i],0);
    for(unsigned i=0;i<env->config->nccompare;++i)timer_del(env->ccompare[i].timer);
    env->sregs[INTENABLE]=env->sregs[INTSET]=0;env->pending_irq_level=0;
    env->yield_needed=0;env->runstall_waiti=false;
    cpu_reset_interrupt(cpu,CPU_INTERRUPT_HARD);cpu->halted=true;
}
static int epoch_close(CPUState *cpu,void *opaque)
{
    LqTcgXtensaInstance *in=opaque;
    if(in->epoch_closed)return 0;
    if(gdbserver_state.init || gdbserver_state.c_cpu || gdbserver_state.g_cpu || gdbserver_state.query_cpu)return -ENOTSUP;
    in->epoch_closing=true;qatomic_store_release(&in->published,0);
    if(!lq_tcg_exit_gate_close(&in->runner.exit_gate))return -EAGAIN;
    if(!in->map_detached){
        epoch_cancel(cpu);epoch_debug_clear(cpu);
        int status=lq_tcg_host_map_close(&in->map,&in->map_receipt);if(status)return status;
        in->map_detached=true;process_queued_cpu_work(cpu);
    }
    if(!lq_tcg_host_map_reclaimed(&in->map_receipt))return -EAGAIN;
    in->host=(LqCpuHost){0};in->io.host=(LqCpuHost){0};
    in->epoch_closed=true;in->epoch_closing=false;return 0;
}
int lq_tcg_xtensa_instance_epoch_close(LqTcgXtensaInstance *in)
{
    int status=owner(in);if(status)return status;
    if(in->phase!=LQ_XTENSA_READY)return -EBUSY;
    return lq_tcg_xtensa_direct_call(in->cpu,epoch_close,in);
}
typedef struct EpochOpen {LqTcgXtensaInstance *in;const LqCpuHost *host;} EpochOpen;
static int epoch_open(CPUState *cpu,void *opaque)
{
    EpochOpen *open=opaque;LqTcgXtensaInstance *in=open->in;
    if(!in->epoch_closed || in->epoch_closing || !in->map_detached || !lq_tcg_host_map_reclaimed(&in->map_receipt))return -EBUSY;
    CPUXtensaState *env=&XTENSA_CPU(cpu)->env;
    /* Restore only owned guest fields. IRQ/timer/AS/config/extension pointers,
     * QOM objects, native clock lattice and host synchronization stay intact.
     * Native reset alone deliberately leaves several guest registers intact. */
#define COLD(field) memcpy(&env->field,&in->cold.field,sizeof(env->field))
    COLD(regs);COLD(pc);COLD(sregs);COLD(uregs);COLD(phys_regs);COLD(fregs);
    COLD(fp_status);COLD(windowbase_next);COLD(loop_live);COLD(exclusive_addr);COLD(exclusive_val);
    COLD(itlb);COLD(dtlb);COLD(mpu_fg);COLD(autorefill_idx);
#undef COLD
    if(env->ext)memset(env->ext,0,sizeof(CPUXtensaEsp32s3State));
    env->runstall=false;cpu_reset(cpu);epoch_cancel(cpu);
    env->time_base=env->ccount_time=qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    env->ccount_base=0;memset(&env->ticks_at,0,sizeof(env->ticks_at));
    if(!lq_tcg_host_io_init(&in->io,cpu,open->host))return -EINVAL;
    int status=lq_tcg_xtensa_runner_init(&in->runner,&in->io);if(status)return status;
    status=lq_tcg_host_map_init(&in->map,&in->io);
    if(status){g_assert(lq_tcg_exit_gate_close(&in->runner.exit_gate));return status;}
    in->map_receipt=(LqTcgHostMapReceipt){0};in->map_detached=false;
    in->host=*open->host;in->epoch_closed=false;qatomic_store_release(&in->published,1);return 0;
}
int lq_tcg_xtensa_instance_epoch_open(LqTcgXtensaInstance *in,const LqCpuHost *host)
{
    int status=owner(in);if(status)return status;
    if(!host || !host->mmio_read || !host->mmio_write)return -EINVAL;
    if(in->phase!=LQ_XTENSA_READY)return -EBUSY;
    EpochOpen open={in,host};return lq_tcg_xtensa_direct_call(in->cpu,epoch_open,&open);
}
typedef struct EpochTime {LqTcgXtensaInstance *in;unsigned op;LqTcgClockSample *out;} EpochTime;
static int epoch_noop(CPUState *cpu,void *opaque){return 0;}
int lq_tcg_xtensa_instance_service_drain(LqTcgXtensaInstance *in)
{
    int status=owner(in);if(status)return status;
    if(in->phase!=LQ_XTENSA_READY || !in->epoch_closed)return -EBUSY;
    return lq_tcg_xtensa_direct_call(in->cpu,epoch_noop,NULL);
}
static int epoch_time(CPUState *cpu,void *opaque)
{
    EpochTime *time=opaque;
    if(time->in->epoch_closing)return -EBUSY;
    if(time->op==2 && !time->in->epoch_closed)return -EBUSY;
    int status=time->op==2?lq_tcg_clock_begin_completed(cpu):time->op==1?lq_tcg_clock_join_completed(cpu):0;
    return status?status:lq_tcg_clock_capture(cpu,time->out);
}
int lq_tcg_xtensa_instance_service_time(LqTcgXtensaInstance *in,unsigned op,LqTcgClockSample *out)
{
    int status=owner(in);if(status)return status;
    if(!out || op>2)return -EINVAL;
    if(in->phase!=LQ_XTENSA_READY)return -EBUSY;
    EpochTime time={in,op,out};return op?lq_tcg_xtensa_direct_call(in->cpu,epoch_time,&time):lq_tcg_xtensa_direct_inspect(in->cpu,epoch_time,&time);
}
