/* Real core/NVIC/SysTick/DWT resets without resetting the board.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu-main.h"
#include "target/arm/cpu.h"
#include "hw/arm/armv7m.h"
#include "hw/resettable.h"
#include "exec/address-spaces.h"
#include "exec/breakpoint.h"
#include "qemu/main-loop.h"
#include "sysemu/cpu-timers.h"
#include "sysemu/runstate.h"
#include "sysemu/sysemu.h"
#include "arm_reset.h"
#include "arm_irq.h"
#include "arm_system.h"
#include "debug_points.h"

#define BASE 0x20001000u
#define DATA 0x20002000u
#define SP 0x2001f000u
#define HANDLER (BASE+0xa0)
static LqTcgHostIo bridge;
static LqTcgArmRunner runner;
static unsigned checks,calls,phase,resets;
static bool initialized,ready,done;
static uint64_t frequency,raw_baseline;
static unsigned control;
#define CHECK(x) do { if(!(x)){fprintf(stderr,"TCG reset check %d: %s\n",__LINE__,#x);abort();}++checks;}while(0)
int __real_tcg_cpu_exec(CPUState *);
int __wrap_tcg_cpu_exec(CPUState *);
int __real_lq_tcg_arm_reset(LqTcgArmRunner *,LqReset);
int __wrap_lq_tcg_arm_reset(LqTcgArmRunner *,LqReset);
void __real_resettable_reset(Object *,ResetType);
void __wrap_resettable_reset(Object *,ResetType);

int __wrap_lq_tcg_arm_reset(LqTcgArmRunner *context,LqReset kind)
{
    CPUState *cpu=context&&context->io ? context->io->cpu : NULL;
    int64_t budget=cpu ? cpu->icount_budget : 0;
    CPUWatchpoint *hit=cpu ? cpu->watchpoint_hit : NULL;
    int status=__real_lq_tcg_arm_reset(context,kind);
    if(!status&&control==1&&kind==LQ_RESET_SYSTEM) {
        context->io->cycles=0;puts("TCG reset fault injection: system counter erased");
    } else if(!status&&control==2&&phase==1) {
        CHECK(lq_tcg_arm_set_irq(cpu,1,false));
        uint8_t bytes[4]={2,0,0,0};
        CHECK(address_space_write(cpu_get_address_space(cpu,0),0xe000e280,MEMTXATTRS_UNSPECIFIED,bytes,4)==MEMTX_OK);
        puts("TCG reset fault injection: held IRQ lost");
    } else if(!status&&control==3&&hit) {
        cpu->watchpoint_hit=hit;puts("TCG reset fault injection: stale hit restored");
    } else if(!status&&control==4&&budget) {
        cpu->icount_budget=budget;puts("TCG reset fault injection: allowance restored");
    }
    fflush(stdout);return status;
}
void __wrap_resettable_reset(Object *object,ResetType type)
{
    if(control==5&&object_dynamic_cast(object,TYPE_SYSTICK)) {
        puts("TCG reset fault injection: SysTick reset discarded");fflush(stdout);return;
    }
    __real_resettable_reset(object,type);
}
static uint32_t read_host(void *o,uint32_t a,unsigned s,uint64_t c,LqMmioResult *r){CHECK(false);return 0;}
static void write_host(void *o,uint32_t a,uint32_t v,unsigned s,uint64_t c,LqMmioResult *r){CHECK(false);}
static uint32_t get(CPUState *cpu,hwaddr address)
{
    uint8_t bytes[4];CHECK(address_space_read(cpu_get_address_space(cpu,0),address,MEMTXATTRS_UNSPECIFIED,bytes,4)==MEMTX_OK);return ldl_le_p(bytes);
}
static void put(CPUState *cpu,hwaddr address,uint32_t value)
{
    uint8_t bytes[4];stl_le_p(bytes,value);
    CHECK(address_space_write(cpu_get_address_space(cpu,0),address,MEMTXATTRS_UNSPECIFIED,bytes,4)==MEMTX_OK);
}
static ARMv7MState *system_of(CPUState *cpu){return ARMV7M(OBJECT(ARM_CPU(cpu)->env.nvic)->parent);}
static void seed(CPUState *cpu,bool external)
{
    CPUARMState *env=&ARM_CPU(cpu)->env;
    put(cpu,0xe000e100,3);
    CHECK(lq_tcg_arm_set_irq(cpu,0,true)&&lq_tcg_arm_set_irq(cpu,0,false));
    if(external)CHECK(lq_tcg_arm_set_irq(cpu,1,true));
    put(cpu,0xe000e400,0x8080);
    put(cpu,0xe000e014,3);put(cpu,0xe000e018,0);put(cpu,0xe000e010,7);
    put(cpu,0xe000edfc,1u<<24);put(cpu,0xe0001004,123);put(cpu,0xe0001000,1);
    put(cpu,0xe000ed98,0x20000000);put(cpu,0xe000ed9c,(3u<<24)|(11u<<1)|1);put(cpu,0xe000ed94,5);
    CHECK(lq_tcg_arm_system_write(cpu,LQ_ARM_PSP,0x2001e000)==0);
    CHECK(lq_tcg_arm_system_write(cpu,LQ_ARM_CONTROL,3)==0);
    CHECK(lq_tcg_arm_system_write(cpu,LQ_ARM_PRIMASK,1)==0);
    CHECK(lq_tcg_arm_system_write(cpu,LQ_ARM_BASEPRI,0x80)==0);
    CHECK(lq_tcg_arm_system_write(cpu,LQ_ARM_FAULTMASK,1)==0);
    env->regs[0]=99;*aa32_vfp_dreg(env,0)=UINT64_C(0x400000003f800000);
    bridge.mmio_exit=true;CHECK(lq_tcg_arm_runner_request_exit(&runner));
}
static void reset_and_check(CPUState *cpu,LqReset kind,bool held_irq)
{
    uint64_t cycles=bridge.cycles,raw=(uint64_t)icount_get_raw();
    int stepping=cpu->singlestep_enabled;
    uint64_t time=qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    CHECK(lq_tcg_arm_reset(&runner,kind)==0);++resets;
    CPUARMState *env=&ARM_CPU(cpu)->env;
    CHECK(bridge.cycles==(kind==LQ_RESET_POWER ? 0 : cycles));
    CHECK((uint64_t)icount_get_raw()==raw&&(uint64_t)qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL)==time);
    CHECK(!cpu->icount_budget&&!cpu->icount_extra&&!cpu->neg.icount_decr.u16.low);
    CHECK(!cpu->halted&&ARM_CPU(cpu)->power_state==PSCI_ON&&env->v7m.exception==0);
    CHECK(cpu->singlestep_enabled==stepping);
    CHECK(env->regs[0]==0&&env->regs[13]==SP&&env->regs[14]==UINT32_MAX&&env->regs[15]==BASE&&env->thumb);
    CHECK(!env->v7m.control[M_REG_NS]&&!env->v7m.primask[M_REG_NS]&&!env->v7m.basepri[M_REG_NS]&&!env->v7m.faultmask[M_REG_NS]);
    CHECK(!*aa32_vfp_dreg(env,0)&&!env->v7m.mpu_ctrl[M_REG_NS]&&!env->pmsav7.drbar[0]&&!env->pmsav7.drsr[0]);
    CHECK(!(get(cpu,0xe000e010)&3)&&get(cpu,0xe000e014)==0&&get(cpu,0xe000e018)==0);
    CHECK(!(get(cpu,0xe0001000)&1)&&get(cpu,0xe0001004)==0&&get(cpu,0xe000edfc)==0);
    CHECK(get(cpu,0xe000e100)==0&&get(cpu,0xe000e200)==(held_irq ? 2 : 0)&&get(cpu,0xe000e300)==0);
    CHECK(!(cpu->interrupt_request&CPU_INTERRUPT_HARD));
    CHECK(!qatomic_read(&runner.exit_requested)&&!bridge.mmio_exit&&!cpu->watchpoint_hit);
    unsigned retained=0;CPUWatchpoint *wp;
    QTAILQ_FOREACH(wp,&cpu->watchpoints,entry) {
        CHECK(!(wp->flags&BP_WATCHPOINT_HIT));
        if(wp->vaddr==DATA+4&&wp->len==4)++retained;
    }
    CHECK(retained==1);
    CHECK(cpu_breakpoint_test(cpu,BASE+0x100,BP_GDB));
    CHECK(get(cpu,DATA)==0x12345678&&get(cpu,0)==SP&&get(cpu,4)==(BASE|1));
    CHECK(get(cpu,0x40023830)==1&&get(cpu,0x40020014)==0xa5a5);
    CHECK(clock_get_hz(system_of(cpu)->cpuclk)==frequency);
    printf("TCG reset state: kind=%u cycles=%" PRIu64 " irq=%u raw=%" PRIu64 " pc=%u\n",kind,bridge.cycles,held_irq,raw,env->regs[15]);fflush(stdout);
}
static void initial(CPUState *cpu)
{
    LqCpuHost host={&runner,read_host,write_host};CHECK(lq_tcg_host_io_init(&bridge,cpu,&host));CHECK(lq_tcg_arm_runner_init(&runner,&bridge)==0);
    CHECK(lq_tcg_breakpoint(cpu,BASE+0x100,true)==0);CHECK(lq_tcg_watchpoint(cpu,DATA+4,4,3,true)==0);
    frequency=clock_get_hz(system_of(cpu)->cpuclk);
    put(cpu,0x40023830,1);put(cpu,0x40020014,0xa5a5);
    uint32_t before=ARM_CPU(cpu)->env.regs[0];
    CHECK(lq_tcg_arm_reset(NULL,LQ_RESET_POWER)==-EINVAL);
    CHECK(lq_tcg_arm_reset(&runner,(LqReset)55)==-EINVAL);
    ++cpu->icount_extra;CHECK(lq_tcg_arm_reset(&runner,LQ_RESET_POWER)==-EINVAL);--cpu->icount_extra;
    CHECK(ARM_CPU(cpu)->env.regs[0]==before);
    cpu_single_step(cpu,SSTEP_ENABLE|SSTEP_NOIRQ|SSTEP_NOTIMER);
    reset_and_check(cpu,LQ_RESET_POWER,false);
    cpu_single_step(cpu,0);
}
int __wrap_tcg_cpu_exec(CPUState *cpu)
{
    if(done)return EXCP_INTERRUPT;
    CHECK(++calls<1000);
    bql_lock();
    if(!initialized){initial(cpu);initialized=true;bql_unlock();return EXCP_INTERRUPT;}
    CPUARMState *env=&ARM_CPU(cpu)->env;
    if(!ready) {
        if(phase==0){phase=1;}
        if(phase==4)env->regs[15]=BASE+0x60;
        if(phase==6) {
            CHECK(lq_tcg_watchpoint(cpu,DATA,4,2,true)==0);env->regs[0]=0x99;env->regs[1]=DATA;env->regs[15]=BASE+0x20;
        }
        if(phase==8){put(cpu,0xe000ed08,0x61000000);env->regs[15]=BASE+0x80;}
        ready=true;
    }
    bql_unlock();
    CHECK(lq_tcg_arm_reset(&runner,LQ_RESET_POWER)==-EINVAL);
    LqTcgArmRunResult answer;
    CHECK(lq_tcg_arm_run_prepared(&runner,phase==1||phase==3||phase==5||phase==9 ? 2 : 16,__real_tcg_cpu_exec,&answer)==0);
    LqRunResult *r=&answer.result;
    if(r->stop==LQ_STOP_EXIT&&!r->cycles)return answer.native.exception;
    bql_lock();
    if(phase==1||phase==3||phase==5||phase==9)CHECK(r->stop==LQ_STOP_BUDGET&&r->cycles==2&&r->instructions==2&&env->regs[0]==8&&r->pc==BASE+4);
    if(phase==1) {
        seed(cpu,true);reset_and_check(cpu,LQ_RESET_SYSTEM,true);
        CHECK(lq_tcg_breakpoint(cpu,HANDLER,true)==0);put(cpu,0xe000e100,2);
    } else if(phase==2) {
        CHECK(r->stop==LQ_STOP_BREAKPOINT&&env->v7m.exception==17&&env->regs[15]==HANDLER);
        CHECK(lq_tcg_arm_set_irq(cpu,1,false));CHECK(lq_tcg_breakpoint(cpu,HANDLER,false)==0);
        uint8_t stack[32],after[32];
        CHECK(address_space_read(cpu_get_address_space(cpu,0),SP-32,MEMTXATTRS_UNSPECIFIED,stack,32)==MEMTX_OK);
        seed(cpu,false);reset_and_check(cpu,LQ_RESET_POWER,false);
        CHECK(address_space_read(cpu_get_address_space(cpu,0),SP-32,MEMTXATTRS_UNSPECIFIED,after,32)==MEMTX_OK&&!memcmp(stack,after,32));
    } else if(phase==4) {
        CHECK(r->stop==LQ_STOP_SLEEP&&cpu->halted&&bridge.cycles==3);reset_and_check(cpu,LQ_RESET_SYSTEM,false);
    } else if(phase==6) {
        CHECK(r->stop==LQ_STOP_WATCHPOINT&&cpu->watchpoint_hit&&get(cpu,DATA)==0x12345678);
        CHECK(lq_tcg_breakpoint(cpu,BASE,true)==0);reset_and_check(cpu,LQ_RESET_SYSTEM,false);
    } else if(phase==7) {
        CHECK(r->stop==LQ_STOP_BREAKPOINT&&!r->cycles&&!cpu->watchpoint_hit);
        CHECK(lq_tcg_breakpoint(cpu,BASE,false)==0);CHECK(lq_tcg_watchpoint(cpu,DATA,4,2,false)==0);
    } else if(phase==8) {
        CHECK(r->stop==LQ_STOP_FAULT&&cpu->halted);reset_and_check(cpu,LQ_RESET_POWER,false);
    }
    printf("TCG reset phase: phase=%u stop=%u cycles=%" PRIu64 "\n",phase,r->stop,bridge.cycles);
    if(++phase==10){CHECK(resets==6&&bridge.cycles==2);done=true;qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);}
    ready=false;bql_unlock();fflush(stdout);return answer.native.exception==EXCP_DEBUG ? EXCP_INTERRUPT : answer.native.exception;
}
int qemu_default_main(void)
{
    int status=qemu_main_loop();CHECK((uint64_t)icount_get_raw()-raw_baseline==10);
    puts("TCG reset native total: instructions=10");qemu_cleanup(status);CHECK(done);
    printf("TCG reset: checks=%u resets=6 power=3 system=3 memory=1 peripheral=1 levels=1 active=1 sleep=1 watch=1 lockup=1 no_phantom=1\n",checks);return status;
}
int(*qemu_main)(void)=qemu_default_main;
int main(int argc,char **argv)
{
    qemu_init(argc,argv);CHECK(first_cpu&&!CPU_NEXT(first_cpu));
    const char *mode=getenv("LQEMU_TCG_RESET_CONTROL");
    control=mode&&!strcmp(mode,"erase-system-counter") ? 1 : mode&&!strcmp(mode,"lose-level") ? 2 :
            mode&&!strcmp(mode,"stale-hit") ? 3 : mode&&!strcmp(mode,"keep-budget") ? 4 : mode&&!strcmp(mode,"skip-systick") ? 5 : 0;
    CHECK(lq_tcg_arm_reset(&runner,LQ_RESET_POWER)==-EINVAL);
    static const uint8_t code[]={7,0x20,1,0x30,0xfe,0xe7},store[]={8,0x60,0xfe,0xe7};
    static const uint8_t wfi[]={0x30,0xbf,0xfe,0xe7},fault[]={0,0xde},handler[]={1,0x37,0x70,0x47};
    CHECK(address_space_write(&address_space_memory,BASE,MEMTXATTRS_UNSPECIFIED,code,sizeof(code))==MEMTX_OK);
    CHECK(address_space_write(&address_space_memory,BASE+0x20,MEMTXATTRS_UNSPECIFIED,store,sizeof(store))==MEMTX_OK);
    CHECK(address_space_write(&address_space_memory,BASE+0x60,MEMTXATTRS_UNSPECIFIED,wfi,sizeof(wfi))==MEMTX_OK);
    CHECK(address_space_write(&address_space_memory,BASE+0x80,MEMTXATTRS_UNSPECIFIED,fault,sizeof(fault))==MEMTX_OK);
    CHECK(address_space_write(&address_space_memory,HANDLER,MEMTXATTRS_UNSPECIFIED,handler,sizeof(handler))==MEMTX_OK);
    uint8_t vectors[0x48]={0};stl_le_p(vectors,SP);stl_le_p(vectors+4,BASE|1);stl_le_p(vectors+0x44,HANDLER|1);
    CHECK(address_space_write_rom(cpu_get_address_space(first_cpu,0),0,MEMTXATTRS_UNSPECIFIED,vectors,sizeof(vectors))==MEMTX_OK);
    uint8_t sentinel[4];stl_le_p(sentinel,0x12345678);
    CHECK(address_space_write(&address_space_memory,DATA,MEMTXATTRS_UNSPECIFIED,sentinel,4)==MEMTX_OK);
    ARM_CPU(first_cpu)->env.thumb=1;raw_baseline=(uint64_t)icount_get_raw();vm_start();return qemu_default_main();
}
