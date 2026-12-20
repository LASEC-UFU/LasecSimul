/* Actual Cortex-M SysTick/NVIC on Core events, on the CPU owner.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu-main.h"
#include "target/arm/cpu.h"
#include "hw/arm/armv7m.h"
#include "hw/resettable.h"
#include "exec/address-spaces.h"
#include "qemu/main-loop.h"
#include "sysemu/cpu-timers.h"
#include "sysemu/runstate.h"
#include "sysemu/sysemu.h"
#include "arm_systick.h"

static unsigned checks, rows, failures;
static bool done;
static int64_t virtual_now;
static LqTcgArmSystick binding;
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"TCG SysTick Core check %d: %s\n",__LINE__,#x); abort(); } ++checks; } while (0)
int __wrap_tcg_cpu_exec(CPUState *cpu);
int64_t __wrap_cpus_get_virtual_clock(void);
int64_t __wrap_cpus_get_virtual_clock(void) { return virtual_now; }
typedef struct Host { LqEvents q; } Host;
static int64_t now_ns(void *opaque) { return (((Host *)opaque)->q.now-500)/1000; }
static int deadline(void *opaque,int64_t ns,LqTime *edge)
{
    if (ns<0 || ns>(INT64_MAX-501)/1000) return -ERANGE;
    const char *control=getenv("LQEMU_TCG_PTIMER_CONTROL");
    *edge=ns*1000+500+(control && !strcmp(control,"phase-one"));return 0;
}
static void failed(void *opaque,int status) { ++failures;CHECK(false); }
static void put(CPUState *cpu,hwaddr addr,uint32_t value)
{
    uint8_t bytes[4];stl_le_p(bytes,value);
    CHECK(address_space_write(cpu_get_address_space(cpu,0),addr,MEMTXATTRS_UNSPECIFIED,bytes,4)==MEMTX_OK);
}
static uint32_t get(CPUState *cpu,hwaddr addr)
{
    uint8_t bytes[4];
    CHECK(address_space_read(cpu_get_address_space(cpu,0),addr,MEMTXATTRS_UNSPECIFIED,bytes,4)==MEMTX_OK);
    return ldl_le_p(bytes);
}
typedef struct Foreign {
    LqTcgArmSystick *binding;
    CPUState *cpu;
    LqTcgPtimerHost *host;
    int bind_status, unbind_status;
    LqTcgArmSystick fresh;
} Foreign;
static void *foreign_owner(void *opaque)
{
    Foreign *f=opaque;lq_tcg_arm_systick_init(&f->fresh);
    f->bind_status=lq_tcg_arm_systick_bind(&f->fresh,f->cpu,f->host);
    f->unbind_status=lq_tcg_arm_systick_unbind(f->binding);
    return NULL;
}
static void scenario(CPUState *cpu,unsigned mode)
{
    ARMv7MState *system=ARMV7M(OBJECT(ARM_CPU(cpu)->env.nvic)->parent);
    SysTickState *s=&system->systick[M_REG_NS];
    CHECK(clock_get(s->cpuclk)==(UINT64_C(125)<<31));
    Host h={0};LqEvent *storage[1];LqTcgArmSystick other;
    lq_tcg_arm_systick_init(&binding);lq_tcg_arm_systick_init(&other);
    LqTime origin=mode==4 ? virtual_now*1000+500 : 500;
    CHECK(lq_events_init(&h.q,storage,1,origin));
    LqTcgPtimerHost host={&h.q,&h,now_ns,deadline,failed,0};
    put(cpu,0xe000e010,4);put(cpu,0xe000ed04,1u<<25);put(cpu,0xe000e018,0);
    CHECK(!system->nvic.vectors[15].pending && !(cpu->interrupt_request&CPU_INTERRUPT_HARD));
    if (mode==4) {put(cpu,0xe000e014,3);put(cpu,0xe000e018,0);put(cpu,0xe000e010,7);}
    CHECK(lq_tcg_arm_systick_bind(&binding,cpu,&host)==0);
    CHECK(binding.route.timer==s->ptimer && binding.cpu==cpu);
    CHECK(mode==4 ? h.q.count==1 && !h.q.reserved :
          lq_events_next(&h.q)==LQ_TIME_NEVER && h.q.reserved==1);
    CHECK(lq_tcg_arm_systick_bind(&other,cpu,&host)==-EINVAL && !other.cpu);
    bql_unlock();CHECK(lq_tcg_arm_systick_unbind(&binding)==-EINVAL);bql_lock();
    CHECK(binding.cpu==cpu && h.q.count+h.q.reserved==1);
    if (mode==0) {
        Foreign f={&binding,cpu,&host};QemuThread worker;
        qemu_thread_create(&worker,"systick-foreign",foreign_owner,&f,QEMU_THREAD_JOINABLE);
        qemu_thread_join(&worker);
        CHECK(f.bind_status==-EINVAL && f.unbind_status==-EINVAL && !f.fresh.cpu);
        CHECK(binding.cpu==cpu && h.q.reserved==1 && !h.q.count);
    }
    if (mode!=4) {
        put(cpu,0xe000e014,3);put(cpu,0xe000e018,0);
        put(cpu,0xe000e010,mode==2 ? 5 : 7);
    }
    LqTime edge=lq_events_next(&h.q);CHECK(edge>h.q.now && edge%1000==500);
    CHECK(!(get(cpu,0xe000e010)&(1u<<16)));
    virtual_now+=1000000;qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL);
    CHECK(!(s->control&(1u<<16)) && !system->nvic.vectors[15].pending);
    size_t fired;
    CHECK(lq_events_run(&h.q,edge-1,10,&fired)==LQ_EVENT_OK && !fired);
    CHECK(!(s->control&(1u<<16)) && !system->nvic.vectors[15].pending);
    CHECK(lq_events_run(&h.q,edge,10,&fired)==LQ_EVENT_OK && fired==1);
    /* First edge reloads CVR from zero; only a decrement to zero triggers. */
    CHECK(!(s->control&(1u<<16)) && !system->nvic.vectors[15].pending);
    LqTime reload=edge;edge=lq_events_next(&h.q);CHECK(edge>reload);
    if (mode==1) {put(cpu,0xe000e014,0);CHECK(lq_events_next(&h.q)==edge);}
    CHECK(lq_events_run(&h.q,edge-1,10,&fired)==LQ_EVENT_OK && !fired);
    CHECK(!(s->control&(1u<<16)) && !system->nvic.vectors[15].pending);
    CHECK(lq_events_run(&h.q,edge,10,&fired)==LQ_EVENT_OK && fired==1);
    CHECK(s->control&(1u<<16));
    CHECK(system->nvic.vectors[15].pending==(mode!=2));
    CHECK(!!(cpu->interrupt_request&CPU_INTERRUPT_HARD)==(mode!=2));
    CHECK(get(cpu,0xe000e010)&(1u<<16));CHECK(!(get(cpu,0xe000e010)&(1u<<16)));
    put(cpu,0xe000ed04,1u<<25);
    CHECK(!system->nvic.vectors[15].pending && !(cpu->interrupt_request&CPU_INTERRUPT_HARD));
    LqTime next=lq_events_next(&h.q);
    if (mode==1) {
        CHECK(next==LQ_TIME_NEVER && h.q.reserved==1 && (get(cpu,0xe000e010)&1));
    } else {
        CHECK(next>edge);
        if (mode==3) {
            /* Observe a nonzero countdown, outside the native special wrap
             * presentation (which itself depends on the current RVR). */
            CHECK(lq_events_run(&h.q,edge+(next-edge)/2,10,&fired)==LQ_EVENT_OK && !fired);
            uint32_t count=get(cpu,0xe000e018);put(cpu,0xe000e014,7);
            CHECK(count && get(cpu,0xe000e018)==count && lq_events_next(&h.q)==next);
        }
        virtual_now+=1000000;qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL);
        CHECK(!(s->control&(1u<<16)) && !system->nvic.vectors[15].pending);
        CHECK(lq_events_run(&h.q,next,10,&fired)==LQ_EVENT_OK && fired==1);
        CHECK(s->control&(1u<<16));
        CHECK(system->nvic.vectors[15].pending==(mode!=2));
    }
    printf("TCG SysTick Core row: mode=%u origin=%" PRId64 " reload=%" PRId64 " first=%" PRId64 " next=%" PRId64 " irq=%u\n",mode,origin,reload,edge,next,mode!=2);fflush(stdout);
    if (mode==3) {
        resettable_reset(OBJECT(s),RESET_TYPE_COLD);
        CHECK(s->control==(clock_has_source(s->refclk) ? 0 : 4));
    }
    else put(cpu,0xe000e010,4);
    put(cpu,0xe000ed04,1u<<25);get(cpu,0xe000e010);
    CHECK(lq_events_next(&h.q)==LQ_TIME_NEVER && h.q.reserved==1);
    CHECK(lq_tcg_arm_systick_unbind(&binding)==0);
    CHECK(!binding.cpu && !binding.route.timer && !h.q.reserved && !h.q.count);
    virtual_now+=1000000;qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL);
    CHECK(!(s->control&(1u<<16)) && !system->nvic.vectors[15].pending);
    ++rows;
}
int __wrap_tcg_cpu_exec(CPUState *cpu)
{
    if (done) return EXCP_INTERRUPT;
    bql_lock();CHECK(current_cpu==cpu && qemu_cpu_is_self(cpu) && !qatomic_read(&cpu->running));
    uint64_t raw=icount_get_raw();
    for (unsigned mode=0;mode<5;++mode) scenario(cpu,mode);
    CHECK((uint64_t)icount_get_raw()==raw && !failures);
    done=true;qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);
    bql_unlock();return EXCP_INTERRUPT;
}
int qemu_default_main(void)
{
    int status=qemu_main_loop();CHECK(done && rows==5);qemu_cleanup(status);
    printf("TCG SysTick Core: checks=%u scenarios=5\n",checks);return status;
}
int (*qemu_main)(void)=qemu_default_main;
int main(int argc,char **argv)
{
    qemu_init(argc,argv);CHECK(first_cpu && !CPU_NEXT(first_cpu));
    lq_tcg_arm_systick_init(&binding);
    CHECK(lq_tcg_arm_systick_bind(&binding,first_cpu,NULL)==-EINVAL && !binding.cpu);
    CHECK(lq_tcg_arm_systick_unbind(&binding)==-EINVAL);
    vm_start();return qemu_default_main();
}
