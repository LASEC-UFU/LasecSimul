/* Real Thumb firmware, native SysTick/NVIC and Core queue slices.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu-main.h"
#include "target/arm/cpu.h"
#include "hw/arm/armv7m.h"
#include "exec/address-spaces.h"
#include "qemu/main-loop.h"
#include "sysemu/cpu-timers.h"
#include "sysemu/runstate.h"
#include "sysemu/sysemu.h"
#include "arm_events.h"
#include "arm_systick.h"
#include "clock_capture.h"
#include "clock_idle.h"
#include "arm_idle.h"
#define BASE 0x20001000u
static LqTcgHostIo io;
static LqTcgArmRunner runner;
static LqTcgArmSystick systick;
static LqEvents queue;
static LqEvent *storage[1];
static LqClock clock_model;
static unsigned checks, calls, notifications, timer_events;
static bool initialized, done;
static uint64_t raw_start, guest_units, idle_total;
static unsigned sleeps;
static LqTcgHostRegion mmio_region;
static MemoryRegion mmio;
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"TCG ARM idle check %d: %s\n",__LINE__,#x); abort(); } ++checks; } while (0)
int __real_tcg_cpu_exec(CPUState *cpu);
int __wrap_tcg_cpu_exec(CPUState *cpu);
int __real_lq_tcg_clock_idle(CPUState *,const LqClock *,const LqClock *,LqTime,bool);
int __wrap_lq_tcg_clock_idle(CPUState *,const LqClock *,const LqClock *,LqTime,bool);
int __wrap_lq_tcg_clock_idle(CPUState *cpu,const LqClock *before,const LqClock *after,LqTime global,bool apply)
{
    const char *control=getenv("LQEMU_TCG_PTIMER_CONTROL");
    if (apply && control && !strcmp(control,"drop-native")) return __real_lq_tcg_clock_idle(cpu,before,after,global,false);
    LqClock shifted=*after;
    if (apply && control && !strcmp(control,"overjump")) CHECK(lq_clock_advance(&shifted,1));
    return __real_lq_tcg_clock_idle(cpu,before,&shifted,global,apply);
}
static uint32_t read_host(void *o,uint32_t a,unsigned size,uint64_t cycle,LqMmioResult *r)
{
    CHECK(a==0x60000000 && size==4);
    uint64_t instructions=(uint64_t)icount_get_raw()-raw_start;
    CHECK(cycle+1>instructions);
    CHECK(qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL)==(int64_t)((cycle+1)*62500/1000));
    printf("TCG ARM idle mmio: cycle=%" PRIu64 " guest=%" PRIu64 "\n",cycle,instructions);fflush(stdout);
    return 0x42;
}
static void write_host(void *o,uint32_t a,uint32_t v,unsigned size,uint64_t cycle,LqMmioResult *r) { CHECK(false); }
static int64_t now_ns(void *opaque)
{
    return qatomic_read(&io.cpu->running) ? qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) : queue.now/1000;
}
static int deadline(void *opaque,int64_t ns,LqTime *edge)
{
    if (ns<0 || ns>=(INT64_MAX/1000)) return -ERANGE;
    *edge=ns*1000;return 0;
}
static void failed(void *opaque,int status) { CHECK(false); }
static void forbidden_timer(void *opaque) { CHECK(false); }
static void counted_timer(void *opaque) { ++*(unsigned *)opaque; }
static void changed(void *opaque)
{
    if (qatomic_read(&io.cpu->running)) {
        ++notifications;
        const char *control=getenv("LQEMU_TCG_PTIMER_CONTROL");
        if (!control || strcmp(control,"drop-notify")) CHECK(lq_tcg_request_exit(io.cpu));
    } else if (queue.running) {
        CHECK(clock_model.now_ps>=queue.now && clock_model.now_ps-queue.now<62500);
        ++timer_events;
        printf("TCG ARM idle timer: at=%" PRId64 " boundary=%" PRId64 " cycles=%" PRIu64 " guest=%" PRIu64 "\n",queue.now,clock_model.now_ps,io.cycles,(uint64_t)icount_get_raw()-raw_start);fflush(stdout);
    }
}
static void put(CPUState *cpu,hwaddr addr,uint32_t value)
{
    uint8_t bytes[4];stl_le_p(bytes,value);
    CHECK(address_space_write(cpu_get_address_space(cpu,0),addr,MEMTXATTRS_UNSPECIFIED,bytes,4)==MEMTX_OK);
}
static void capture(CPUState *cpu)
{
    LqTcgClockSample sample;CHECK(lq_tcg_clock_capture(cpu,&sample)==0 && !sample.bias_ns);
    if (sample.mode==LQ_TCG_CLOCK_RATIONAL) CHECK(lq_clock_compare(&sample.own,&clock_model)==0);
    else CHECK(sample.legacy_own_ns*1000.0==clock_model.now_ps && !clock_model.phase);
}
static int forbidden_execute(CPUState *cpu) { CHECK(false);return EXCP_INTERRUPT; }
static void stop_event(LqEvents *q,LqEvent *e,void *opaque) { CHECK(lq_events_stop(q)); }
static void guards(CPUState *cpu)
{
    LqTcgArmEventResult out,copy;memset(&out,0xa5,sizeof(out));copy=out;
    uint64_t budget=cpu->icount_budget,raw=icount_get_raw();CHECK(budget>0);
    CHECK(lq_tcg_arm_run_events(&runner,&queue,&clock_model,1,1,forbidden_execute,&out)==-EINVAL);
    CHECK(!memcmp(&out,&copy,sizeof(out)));
    bql_unlock();
    LqClock bad=clock_model;bad.phase=bad.hz;
    CHECK(lq_tcg_arm_run_events(&runner,&queue,&bad,1,1,forbidden_execute,&out)==-EINVAL);
    CHECK(!memcmp(&out,&copy,sizeof(out)) && bad.phase==bad.hz);
    CHECK(lq_tcg_arm_run_events(&runner,&queue,&clock_model,1,1,NULL,&out)==-EINVAL);
    CHECK(!memcmp(&out,&copy,sizeof(out)));
    LqEvents local;LqEvent *slots[1],stop;
    CHECK(lq_events_init(&local,slots,1,0));lq_event_init(&stop,stop_event,NULL);
    CHECK(lq_events_schedule(&local,&stop,0,0)==LQ_EVENT_OK);
    CHECK(lq_tcg_arm_run_events(&runner,&local,&clock_model,1,0,forbidden_execute,&out)==0);
    CHECK(!out.ran && !out.fired && out.queue_status==LQ_EVENT_LIMIT && local.count==1);
    CHECK(lq_tcg_arm_run_events(&runner,&local,&clock_model,1,1,forbidden_execute,&out)==0);
    CHECK(!out.ran && out.fired==1 && out.queue_status==LQ_EVENT_STOPPED && !local.count);
    io.cycles=UINT64_MAX;
    CHECK(lq_tcg_arm_run_events(&runner,&queue,&clock_model,1,1,forbidden_execute,&out)==0);
    CHECK(!out.ran && out.counter_exhausted && !out.time_exhausted);io.cycles=0;
    LqClock end=clock_model;end.now_ps=LQ_TIME_NEVER-1;
    CHECK(lq_events_init(&local,slots,1,end.now_ps));
    CHECK(lq_tcg_arm_run_events(&runner,&local,&end,1,1,forbidden_execute,&out)==0);
    CHECK(!out.ran && out.time_exhausted && !out.counter_exhausted && end.now_ps==LQ_TIME_NEVER-1);
    bql_lock();CHECK((uint64_t)cpu->icount_budget==budget && (uint64_t)icount_get_raw()==raw);
    CHECK(!clock_model.now_ps && !queue.now && !io.cycles && queue.reserved==1);
    puts("TCG ARM idle guards: refusal=3 limit=1 stop=1 counter=1 time=1");
}
int __wrap_tcg_cpu_exec(CPUState *cpu)
{
    if (done) return EXCP_INTERRUPT;
    CHECK(++calls<1000);
    bql_lock();
    if (!initialized) {
        LqCpuHost host={NULL,read_host,write_host};
        CHECK(lq_tcg_host_io_init(&io,cpu,&host));CHECK(lq_tcg_arm_runner_init(&runner,&io)==0);
        CHECK(lq_tcg_host_region_init(&mmio_region,&io,0x60000000,4096,LQ_ACCESS_READ));
        LqTcgClockSample initial;CHECK(lq_tcg_clock_capture(cpu,&initial)==0);
        if (initial.mode==LQ_TCG_CLOCK_RATIONAL) clock_model=initial.own;
        else CHECK(lq_clock_init(&clock_model,0,16000000));
        CHECK(lq_events_init(&queue,storage,1,0));
        lq_tcg_arm_systick_init(&systick);
        LqTcgPtimerHost timers={&queue,NULL,now_ns,deadline,failed,0,changed};
        CHECK(lq_tcg_arm_systick_bind(&systick,cpu,&timers)==0);
        put(cpu,0x2000003c,(BASE+0x40)|1);put(cpu,0xe000ed08,0x20000000);
        ARM_CPU(cpu)->env.regs[15]=BASE;ARM_CPU(cpu)->env.regs[13]=0x2001f000;
        ARM_CPU(cpu)->env.regs[1]=0xe000e010;
        ARM_CPU(cpu)->env.regs[2]=0x60000000;
        raw_start=icount_get_raw();guards(cpu);initialized=true;
    }
    capture(cpu);bql_unlock();
    LqTcgArmEventResult answer;
    CHECK(lq_tcg_arm_run_events(&runner,&queue,&clock_model,MIN(16,32-guest_units),64,__real_tcg_cpu_exec,&answer)==0);
    CHECK(answer.queue_status==LQ_EVENT_OK && answer.ran && !answer.time_exhausted && !answer.counter_exhausted);
    CHECK(answer.run.result.cycles<=answer.limit && queue.now==clock_model.now_ps);
    bql_lock();capture(cpu);
    guest_units=(uint64_t)icount_get_raw()-raw_start;
    if (answer.run.result.stop==LQ_STOP_SLEEP && guest_units<32) {
        ++sleeps;CHECK(cpu->halted);
        LqEvents empty;LqEvent *slot[1];CHECK(lq_events_init(&empty,slot,1,clock_model.now_ps));
        LqTcgArmIdleResult idle;LqClock unchanged=clock_model;uint64_t prior=io.cycles;
        if (!cpu_has_work(cpu)) {
            CHECK(lq_tcg_arm_idle_events(&runner,&empty,&clock_model,16,&idle)==0 && idle.no_event && !idle.advanced);
            CHECK(!memcmp(&clock_model,&unchanged,sizeof(unchanged)) && io.cycles==prior);
            CHECK(lq_tcg_arm_idle_events(&runner,&queue,&clock_model,0,&idle)==0 && idle.queue_status==LQ_EVENT_LIMIT && !idle.advanced);
            CHECK(!memcmp(&clock_model,&unchanged,sizeof(unchanged)) && io.cycles==prior);
        }
        unsigned rounds=0;
        while (!cpu_has_work(cpu)) {
            CHECK(++rounds<32);
            uint64_t raw=icount_get_raw(),budget=cpu->icount_budget,local=io.cycles;
            LqClock proposed=clock_model;LqTime edge=lq_events_next(&queue);
            CHECK(edge!=LQ_TIME_NEVER && lq_clock_advance(&proposed,lq_clock_cycles_to(&proposed,edge)));
            if (rounds==1) {
                LqClock reversed=clock_model;--reversed.now_ps;
                CHECK(lq_tcg_clock_idle(cpu,&clock_model,&reversed,edge,true)==-EINVAL);
                LqClock wrong=clock_model;++wrong.now_ps;
                CHECK(lq_tcg_clock_idle(cpu,&wrong,&proposed,edge,true)==-EXDEV);
                LqClock overshoot=proposed;CHECK(lq_clock_advance(&overshoot,1));
                CHECK(lq_tcg_clock_idle(cpu,&clock_model,&overshoot,edge,true)==-EINVAL);
                LqTcgClockSample before;CHECK(lq_tcg_clock_capture(cpu,&before)==0);
                CHECK(lq_tcg_clock_idle(cpu,&clock_model,&proposed,0,true)==-ERANGE);
                QEMUTimer *native=timer_new_ns(QEMU_CLOCK_VIRTUAL,forbidden_timer,NULL);
                /* No notification: ordinary timer_mod itself starts native
                 * idle warp in sleep=off, before the refusal under test. */
                timer_reload_ns(native,before.reported_global_ns+1);
                CHECK(lq_tcg_clock_idle(cpu,&clock_model,&proposed,edge,true)==-EAGAIN);
                LqTcgArmIdleResult preserved;memset(&idle,0xa5,sizeof(idle));preserved=idle;
                CHECK(lq_tcg_arm_idle_events(&runner,&queue,&clock_model,16,&idle)==-EAGAIN);
                CHECK(!memcmp(&idle,&preserved,sizeof(idle)) && io.cycles==local);
                timer_free(native);
                LqTcgClockSample retained;CHECK(lq_tcg_clock_capture(cpu,&retained)==0);
                CHECK(retained.reported_global_ns==before.reported_global_ns);
            }
            CHECK(lq_tcg_clock_idle(cpu,&clock_model,&proposed,edge,false)==0);capture(cpu);
            const char *control=getenv("LQEMU_TCG_PTIMER_CONTROL");
            if (control && !strcmp(control,"next")) {
                LqTcgIdleStep step, preserved;memset(&step,0xa5,sizeof(step));preserved=step;
                CHECK(lq_tcg_clock_idle_next(cpu,edge,queue.now,1,UINT64_MAX,&step)==-EXDEV);
                CHECK(!memcmp(&step,&preserved,sizeof(step)));
                CHECK(lq_tcg_clock_idle_next(cpu,edge,queue.now,0,0,&step)==-ERANGE);
                CHECK(!memcmp(&step,&preserved,sizeof(step)));
                CHECK(lq_tcg_clock_idle_next(cpu,LQ_TIME_NEVER,queue.now,0,UINT64_MAX,&step)==-ENOENT);
                CHECK(!memcmp(&step,&preserved,sizeof(step)));capture(cpu);
                unsigned native_count=0;
                LqTcgClockSample at;CHECK(lq_tcg_clock_capture(cpu,&at)==0);
                QEMUTimer *native=timer_new_ns(QEMU_CLOCK_VIRTUAL,counted_timer,&native_count);
                timer_reload_ns(native,at.reported_global_ns);
                CHECK(lq_tcg_clock_idle_next(cpu,edge,queue.now,0,UINT64_MAX,&step)==0);
                CHECK(step.native && step.native_due_now && !step.cycles && !native_count);
                CHECK(lq_clock_compare(&step.clock,&clock_model)==0 && (uint64_t)icount_get_raw()==raw);
                CHECK(qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL) && native_count==1);
                timer_free(native);capture(cpu);
                /* A native deadline after the rounded CPU edge must win over the later
                 * Core event. The 16 MHz CPU joins on its next 62500 ps cycle;
                 * the IRQ oracle's total idle time remains unchanged. */
                native_count=0;native=timer_new_ns(QEMU_CLOCK_VIRTUAL,counted_timer,&native_count);
                int64_t future_native_ns=(clock_model.now_ps+999)/1000+1;
                timer_reload_ns(native,future_native_ns);
                CHECK(lq_tcg_clock_idle_next(cpu,edge,queue.now,0,UINT64_MAX-io.cycles,&step)==0);
                CHECK(step.native && !step.native_due_now && step.cycles==1);
                CHECK(step.edge==future_native_ns*1000 && step.clock.now_ps==clock_model.now_ps+62500);
                clock_model=step.clock;io.cycles+=step.cycles;local+=step.cycles;idle_total+=step.cycles;
                CHECK((uint64_t)icount_get_raw()==raw && (uint64_t)cpu->icount_budget==budget);
                CHECK(qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL) && native_count==1);
                timer_free(native);capture(cpu);
                CHECK(lq_tcg_clock_idle_next(cpu,edge,queue.now,0,UINT64_MAX-io.cycles,&step)==0);
                CHECK(!step.native && step.edge==edge && step.cycles>0);
                clock_model=step.clock;io.cycles+=step.cycles;
                idle=(LqTcgArmIdleResult){.advanced=true,.idle_cycles=step.cycles};
                idle.queue_status=lq_events_run(&queue,step.edge,16,&idle.fired);
                idle.wakeup=cpu_has_work(cpu);
            } else CHECK(lq_tcg_arm_idle_events(&runner,&queue,&clock_model,16,&idle)==0);
            CHECK(idle.queue_status==LQ_EVENT_OK && idle.advanced && idle.fired==1 && !idle.no_event);
            CHECK((uint64_t)icount_get_raw()==raw && (uint64_t)cpu->icount_budget==budget);
            CHECK(io.cycles==local+idle.idle_cycles);idle_total+=idle.idle_cycles;
            capture(cpu);
            LqTcgClockSample sample;CHECK(lq_tcg_clock_capture(cpu,&sample)==0);
            CHECK(sample.reported_global_ns==queue.now/1000);
        }
        CHECK(lq_tcg_arm_idle_events(&runner,&queue,&clock_model,16,&idle)==0 && idle.wakeup && !idle.advanced && !idle.fired);
    }
    if (guest_units==32) {
        CHECK(io.cycles==guest_units+idle_total && sleeps>0 && notifications==1);
        printf("TCG ARM idle state: guest=%" PRIu64 " idle=%" PRIu64 " elapsed=%" PRIu64 " handlers=%u loops=%u pc=%u exception=%u timers=%u sleeps=%u\n",
               guest_units,idle_total,io.cycles,ARM_CPU(cpu)->env.regs[7],ARM_CPU(cpu)->env.regs[4],ARM_CPU(cpu)->env.regs[15],ARM_CPU(cpu)->env.v7m.exception,timer_events,sleeps);fflush(stdout);
        put(cpu,0xe000e010,4);put(cpu,0xe000ed04,1u<<25);
        CHECK(lq_tcg_arm_systick_unbind(&systick)==0 && !queue.count && !queue.reserved);
        done=true;qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);
    }
    bql_unlock();return answer.run.native.exception;
}
int qemu_default_main(void)
{
    int status=qemu_main_loop();CHECK(done);qemu_cleanup(status);
    printf("TCG ARM idle: checks=%u guest=32 notify=1\n",checks);return status;
}
int (*qemu_main)(void)=qemu_default_main;
int main(int argc,char **argv)
{
    qemu_init(argc,argv);CHECK(first_cpu && !CPU_NEXT(first_cpu));
    const uint8_t code[]={3,0x20,0x48,0x60,0,0x20,0x88,0x60,7,0x20,8,0x60,0x30,0xbf,1,0x34,0x10,0x68,0xfb,0xe7};
    const uint8_t handler[]={1,0x37,0x70,0x47};
    CHECK(address_space_write(&address_space_memory,BASE,MEMTXATTRS_UNSPECIFIED,code,sizeof(code))==MEMTX_OK);
    CHECK(address_space_write(&address_space_memory,BASE+0x40,MEMTXATTRS_UNSPECIFIED,handler,sizeof(handler))==MEMTX_OK);
    memory_region_init_io(&mmio,NULL,&lq_tcg_host_region_ops,&mmio_region,"arm-idle-mmio",4096);
    memory_region_add_subregion(get_system_memory(),0x60000000,&mmio);
    ARM_CPU(first_cpu)->env.thumb=1;vm_start();return qemu_default_main();
}
