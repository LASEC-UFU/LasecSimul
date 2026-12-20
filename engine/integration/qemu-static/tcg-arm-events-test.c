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
#define BASE 0x20001000u
static LqTcgHostIo io;
static LqTcgArmRunner runner;
static LqTcgArmSystick systick;
static LqEvents queue;
static LqEvent *storage[1];
static LqClock clock_model;
static unsigned checks, calls, notifications, timer_events;
static bool initialized, done;
static uint64_t raw_start;
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"TCG ARM events check %d: %s\n",__LINE__,#x); abort(); } ++checks; } while (0)
int __real_tcg_cpu_exec(CPUState *cpu);
int __wrap_tcg_cpu_exec(CPUState *cpu);
uint64_t __real_lq_clock_cycles_to(const LqClock *,LqTime);
uint64_t __wrap_lq_clock_cycles_to(const LqClock *,LqTime);
uint64_t __wrap_lq_clock_cycles_to(const LqClock *c,LqTime deadline)
{
    uint64_t result=__real_lq_clock_cycles_to(c,deadline);
    const char *control=getenv("LQEMU_TCG_PTIMER_CONTROL");
    return result+(control && !strcmp(control,"late-budget") && result<UINT64_MAX);
}
static uint32_t read_host(void *o,uint32_t a,unsigned size,uint64_t cycle,LqMmioResult *r) { CHECK(false);return 0; }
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
static void changed(void *opaque)
{
    if (qatomic_read(&io.cpu->running)) {
        ++notifications;
        const char *control=getenv("LQEMU_TCG_PTIMER_CONTROL");
        if (!control || strcmp(control,"drop-notify")) CHECK(lq_tcg_request_exit(io.cpu));
    } else if (queue.running) {
        CHECK(clock_model.now_ps>=queue.now && clock_model.now_ps-queue.now<62500);
        ++timer_events;
        printf("TCG ARM events timer: at=%" PRId64 " boundary=%" PRId64 " cycles=%" PRIu64 "\n",queue.now,clock_model.now_ps,io.cycles);fflush(stdout);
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
static int refused_prepare(void *opaque, CPUState *cpu, LqClock *clock)
{
    CHECK(bql_locked() && current_cpu == cpu && !cpu->running);
    return -EAGAIN;
}
static int invalid_prepare(void *opaque, CPUState *cpu, LqClock *clock)
{
    CHECK(bql_locked());clock->phase = clock->hz;return 0;
}
static int rewind_prepare(void *opaque, CPUState *cpu, LqClock *clock)
{
    CHECK(bql_locked());clock->now_ps = 0;return 0;
}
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
    LqTcgArmEventHooks hooks = {.prepare = refused_prepare};
    CHECK(lq_tcg_arm_run_events_hooked(&runner,&local,&clock_model,1,1,forbidden_execute,&hooks,&out)==0);
    CHECK(out.clock_status == -EAGAIN && !out.ran && !out.fired && local.count == 1);
    hooks.prepare = invalid_prepare;
    CHECK(lq_tcg_arm_run_events_hooked(&runner,&local,&clock_model,1,1,forbidden_execute,&hooks,&out)==0);
    CHECK(out.clock_status == -ERANGE && !out.ran && !out.fired && local.count == 1 && !clock_model.now_ps && !clock_model.phase);
    LqEvents future;LqEvent *future_slots[1];LqClock future_clock = clock_model;
    future_clock.now_ps = 1000;CHECK(lq_events_init(&future,future_slots,1,1000));
    hooks.prepare = rewind_prepare;
    CHECK(lq_tcg_arm_run_events_hooked(&runner,&future,&future_clock,1,1,forbidden_execute,&hooks,&out)==0);
    CHECK(out.clock_status == -ERANGE && !out.ran && !out.fired && future.now == 1000 && future_clock.now_ps == 1000);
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
    puts("TCG ARM events guards: refusal=3 limit=1 stop=1 counter=1 time=1");
}
int __wrap_tcg_cpu_exec(CPUState *cpu)
{
    if (done) return EXCP_INTERRUPT;
    CHECK(++calls<1000);
    bql_lock();
    if (!initialized) {
        LqCpuHost host={NULL,read_host,write_host};
        CHECK(lq_tcg_host_io_init(&io,cpu,&host));CHECK(lq_tcg_arm_runner_init(&runner,&io)==0);
        CHECK(lq_clock_init(&clock_model,0,16000000));CHECK(lq_events_init(&queue,storage,1,0));
        lq_tcg_arm_systick_init(&systick);
        LqTcgPtimerHost timers={&queue,NULL,now_ns,deadline,failed,0,changed};
        CHECK(lq_tcg_arm_systick_bind(&systick,cpu,&timers)==0);
        put(cpu,0x2000003c,(BASE+0x40)|1);put(cpu,0xe000ed08,0x20000000);
        ARM_CPU(cpu)->env.regs[15]=BASE;ARM_CPU(cpu)->env.regs[13]=0x2001f000;
        ARM_CPU(cpu)->env.regs[1]=0xe000e010;
        raw_start=icount_get_raw();guards(cpu);initialized=true;
    }
    capture(cpu);bql_unlock();
    LqTcgArmEventResult answer;
    CHECK(lq_tcg_arm_run_events(&runner,&queue,&clock_model,MIN(16,64-io.cycles),64,__real_tcg_cpu_exec,&answer)==0);
    CHECK(answer.queue_status==LQ_EVENT_OK && answer.ran && !answer.time_exhausted && !answer.counter_exhausted);
    CHECK(answer.run.result.cycles<=answer.limit && queue.now==clock_model.now_ps);
    bql_lock();capture(cpu);
    if (io.cycles==64) {
        CHECK((uint64_t)icount_get_raw()-raw_start==64);
        CHECK(ARM_CPU(cpu)->env.regs[7]==14 && ARM_CPU(cpu)->env.regs[4]==15);
        CHECK(ARM_CPU(cpu)->env.v7m.exception==0 && ARM_CPU(cpu)->env.regs[15]==BASE+12);
        CHECK(notifications==1 && timer_events==15);
        put(cpu,0xe000e010,4);put(cpu,0xe000ed04,1u<<25);
        CHECK(lq_tcg_arm_systick_unbind(&systick)==0 && !queue.count && !queue.reserved);
        done=true;qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);
    }
    bql_unlock();return answer.run.native.exception;
}
int qemu_default_main(void)
{
    int status=qemu_main_loop();CHECK(done);qemu_cleanup(status);
    printf("TCG ARM events: checks=%u cycles=64 handlers=14 loops=15 timers=15 notify=1\n",checks);return status;
}
int (*qemu_main)(void)=qemu_default_main;
int main(int argc,char **argv)
{
    qemu_init(argc,argv);CHECK(first_cpu && !CPU_NEXT(first_cpu));
    const uint8_t code[]={3,0x20,0x48,0x60,0,0x20,0x88,0x60,7,0x20,8,0x60,1,0x34,0xfd,0xe7};
    const uint8_t handler[]={1,0x37,0x70,0x47};
    CHECK(address_space_write(&address_space_memory,BASE,MEMTXATTRS_UNSPECIFIED,code,sizeof(code))==MEMTX_OK);
    CHECK(address_space_write(&address_space_memory,BASE+0x40,MEMTXATTRS_UNSPECIFIED,handler,sizeof(handler))==MEMTX_OK);
    ARM_CPU(first_cpu)->env.thumb=1;vm_start();return qemu_default_main();
}
