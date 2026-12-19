/* Public stop reasons from real Cortex-M execution.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu-main.h"
#include "target/arm/cpu.h"
#include "exec/address-spaces.h"
#include "qemu/main-loop.h"
#include "qemu/thread.h"
#include "sysemu/runstate.h"
#include "sysemu/sysemu.h"
#include "arm_run.h"
#include "debug_points.h"
#include "arm_irq.h"

#define BASE 0x20001000u
#define DATA 0x20002000u
static LqTcgHostIo bridge;
static LqTcgHostRegion region;
static LqTcgArmRunner runner;
static MemoryRegion mmio;
static QemuThread worker;
static QemuEvent entered,sent;
static unsigned phase,calls,checks,reads,writes,seen[7];
static bool initialized,ready,done;
static unsigned control;
#define CHECK(x) do { if(!(x)){fprintf(stderr,"TCG run check %d: %s\n",__LINE__,#x);abort();}++checks;}while(0)
int __real_tcg_cpu_exec(CPUState *);
int __wrap_tcg_cpu_exec(CPUState *);
int __real_lq_tcg_arm_run_prepared(LqTcgArmRunner *,uint64_t,int(*)(CPUState *),LqTcgArmRunResult *);
int __wrap_lq_tcg_arm_run_prepared(LqTcgArmRunner *,uint64_t,int(*)(CPUState *),LqTcgArmRunResult *);
bool __real_lq_tcg_arm_runner_request_exit(LqTcgArmRunner *);
bool __wrap_lq_tcg_arm_runner_request_exit(LqTcgArmRunner *);

int __wrap_lq_tcg_arm_run_prepared(LqTcgArmRunner *context,uint64_t limit,int(*execute)(CPUState *),LqTcgArmRunResult *result)
{
    int status=__real_lq_tcg_arm_run_prepared(context,limit,execute,result);
    if(!status&&((control==1&&result->result.stop==LQ_STOP_STEP)||
       (control==2&&result->result.stop==LQ_STOP_SLEEP)||
       (control==3&&result->result.stop==LQ_STOP_FAULT))) {
        result->result.stop=control==1 ? LQ_STOP_BREAKPOINT : control==2 ? LQ_STOP_BUDGET : LQ_STOP_SLEEP;
        puts("TCG run fault injection: stop reason replaced");fflush(stdout);
    }
    return status;
}
bool __wrap_lq_tcg_arm_runner_request_exit(LqTcgArmRunner *context)
{
    if(control==4&&context) {puts("TCG run fault injection: request discarded");fflush(stdout);return true;}
    return __real_lq_tcg_arm_runner_request_exit(context);
}

static uint32_t read_host(void *opaque,uint32_t addr,unsigned size,uint64_t cycle,LqMmioResult *r)
{
    CHECK(opaque==&runner&&addr==0x60000000&&size==4&&(phase==6||phase==7));
    ++reads;
    if(phase==7){qemu_event_set(&entered);qemu_event_wait(&sent);}
    return 5;
}
static void write_host(void *opaque,uint32_t addr,uint32_t value,unsigned size,uint64_t cycle,LqMmioResult *r)
{
    CHECK(opaque==&runner&&(phase==6||phase==7)&&addr==0x60000000&&size==4&&value==6);
    ++writes;r->exit=phase==6;
}
static void *requester(void *opaque)
{
    qemu_event_wait(&entered);
    CHECK(!qemu_cpu_is_self(bridge.cpu)&&qatomic_read(&bridge.cpu->running));
    CHECK(lq_tcg_arm_runner_request_exit(&runner));qemu_event_set(&sent);return NULL;
}
static uint32_t data(void)
{
    uint8_t bytes[4];CHECK(address_space_read(&address_space_memory,DATA,MEMTXATTRS_UNSPECIFIED,bytes,4)==MEMTX_OK);
    return ldl_le_p(bytes);
}
static void write32(CPUState *cpu,hwaddr addr,uint32_t value)
{
    uint8_t bytes[4];stl_le_p(bytes,value);
    CHECK(address_space_write(cpu_get_address_space(cpu,0),addr,MEMTXATTRS_UNSPECIFIED,bytes,4)==MEMTX_OK);
}
static void initial(CPUState *cpu)
{
    LqCpuHost host={&runner,read_host,write_host};
    CHECK(lq_tcg_host_io_init(&bridge,cpu,&host));
    CHECK(lq_tcg_host_region_init(&region,&bridge,0x60000000,4096,3));
    CHECK(lq_tcg_arm_runner_init(&runner,&bridge)==0);
    CHECK(!lq_tcg_arm_runner_request_exit(NULL));
    LqTcgArmRunResult untouched,copy;memset(&untouched,0xa5,sizeof(untouched));copy=untouched;
    CHECK(lq_tcg_arm_run_prepared(&runner,1,__real_tcg_cpu_exec,&untouched)==-EINVAL);
    CHECK(!memcmp(&untouched,&copy,sizeof(copy)));
    write32(cpu,0x20000040,(BASE+0xa0)|1);write32(cpu,0xe000ed08,0x20000000);write32(cpu,0xe000e100,1);
}
static void setup(CPUState *cpu)
{
    CPUARMState *env=&ARM_CPU(cpu)->env;
    if(phase!=12){env->regs[15]=BASE;env->regs[0]=17;env->regs[13]=0x2001f000;}
    if(phase==2) {
        CHECK(lq_tcg_breakpoint(cpu,BASE,true)==0);
    }
    if(phase==3) {
        CHECK(lq_tcg_breakpoint(cpu,BASE+2,true)==0);
        cpu_single_step(cpu,SSTEP_ENABLE|SSTEP_NOIRQ|SSTEP_NOTIMER);
    }
    if(phase==4) {
        cpu_single_step(cpu,0);env->regs[15]=BASE+0x20;env->regs[1]=DATA;
        CHECK(lq_tcg_watchpoint(cpu,DATA,4,2,true)==0);
    }
    if(phase==5){env->regs[15]=BASE+0x20;env->regs[1]=DATA;}
    if(phase==6||phase==7){env->regs[15]=BASE+0x40;env->regs[1]=0x60000000;}
    if(phase==8)CHECK(lq_tcg_arm_runner_request_exit(&runner));
    if(phase==9) {
        CHECK(cpu->icount_budget>=2);cpu->icount_budget=2;cpu->icount_extra=0;cpu->neg.icount_decr.u16.low=2;
    }
    if(phase==11){env->regs[15]=BASE+0x60;env->regs[7]=0;}
    if(phase==13){write32(cpu,0xe000ed08,0x61000000);env->regs[15]=BASE+0x80;}
}
static int native_service(CPUState *cpu){return EXCP_ATOMIC;}
int __wrap_tcg_cpu_exec(CPUState *cpu)
{
    if(done)return EXCP_INTERRUPT;
    CHECK(++calls<1000);
    bql_lock();if(!initialized){initial(cpu);initialized=true;}if(!ready){setup(cpu);ready=true;}bql_unlock();
    CPUARMState *env=&ARM_CPU(cpu)->env;
    LqTcgArmRunResult answer;
    uint64_t limit=phase==0 ? 0 : phase==1 ? 2 : phase==5 ? 1 : phase==9 ? 10 : 16;
    if(phase==10) {
        CHECK(lq_tcg_arm_runner_request_exit(&runner));
        CHECK(lq_tcg_arm_run_prepared(&runner,limit,native_service,&answer)==1);
        CHECK(!answer.has_stop&&answer.native.exception==EXCP_ATOMIC&&!answer.result.cycles&&!answer.result.instructions);
        CHECK(qatomic_read(&runner.exit_requested));
    }
    CHECK(lq_tcg_arm_run_prepared(&runner,limit,__real_tcg_cpu_exec,&answer)==0&&answer.has_stop);
    LqRunResult *r=&answer.result;
    if(r->stop==LQ_STOP_EXIT&&!r->cycles&&phase!=8&&phase!=10) return answer.native.exception;
    CHECK(r->cycles<=limit&&r->instructions<=r->cycles&&r->pc==env->regs[15]&&r->stop>=LQ_STOP_BUDGET&&r->stop<=LQ_STOP_FAULT);
    ++seen[r->stop];
    printf("TCG run observation: phase=%u stop=%u cycles=%" PRIu64 " instructions=%" PRIu64 " pc=%u exception=%d r0=%u\n",phase,r->stop,r->cycles,r->instructions,r->pc,answer.native.exception,env->regs[0]);fflush(stdout);
    if(phase==0)CHECK(r->stop==LQ_STOP_BUDGET&&!r->cycles&&!r->instructions&&r->pc==BASE);
    else if(phase==1)CHECK(r->stop==LQ_STOP_BUDGET&&r->cycles==2&&r->instructions==2&&env->regs[0]==6&&r->pc==BASE+4);
    else if(phase==2) {
        CHECK(r->stop==LQ_STOP_BREAKPOINT&&!r->cycles&&r->pc==BASE&&env->regs[0]==17);
        bql_lock();CHECK(lq_tcg_breakpoint(cpu,BASE,false)==0);bql_unlock();
    } else if(phase==3) {
        CHECK(r->stop==LQ_STOP_STEP&&r->cycles==1&&r->instructions==1&&r->pc==BASE+2&&env->regs[0]==5);
        bql_lock();CHECK(lq_tcg_breakpoint(cpu,BASE+2,false)==0);bql_unlock();
    } else if(phase==4) {
        CHECK(r->stop==LQ_STOP_WATCHPOINT&&r->pc==BASE+0x20&&data()==0);
        bql_lock();CHECK(lq_tcg_watchpoint(cpu,DATA,4,2,false)==0);bql_unlock();
    } else if(phase==5)CHECK(r->stop==LQ_STOP_BUDGET&&r->cycles==1&&r->instructions==1&&r->pc==BASE+0x22&&data()==17);
    else if(phase==6)CHECK(r->stop==LQ_STOP_EXIT&&bridge.mmio_exit&&r->cycles==3&&r->instructions==3&&r->pc==BASE+0x46&&reads==1&&writes==1);
    else if(phase==7)CHECK(r->stop==LQ_STOP_EXIT&&!bridge.mmio_exit&&r->cycles==1&&r->instructions==1&&r->pc==BASE+0x42&&env->regs[0]==5&&reads==2);
    else if(phase==8||phase==10)CHECK(r->stop==LQ_STOP_EXIT&&!r->cycles&&!r->instructions&&r->pc==BASE&&env->regs[0]==17);
    else if(phase==9)CHECK(r->stop==LQ_STOP_EXIT&&r->cycles==2&&r->instructions==2&&answer.native.granted==2&&env->regs[0]==6);
    else if(phase==11) {
        CHECK(r->stop==LQ_STOP_SLEEP&&r->cycles==1&&r->instructions==1&&cpu->halted&&r->pc==BASE+0x62);
        LqTcgArmRunResult zero;
        CHECK(lq_tcg_arm_run_prepared(&runner,0,__real_tcg_cpu_exec,&zero)==0&&zero.result.stop==LQ_STOP_SLEEP&&!zero.result.cycles);
        CHECK(lq_tcg_arm_runner_request_exit(&runner));
        CHECK(lq_tcg_arm_run_prepared(&runner,0,__real_tcg_cpu_exec,&zero)==0&&zero.result.stop==LQ_STOP_EXIT&&!zero.result.cycles);
        bql_lock();CHECK(lq_tcg_arm_set_irq(cpu,0,true)&&lq_tcg_arm_set_irq(cpu,0,false));bql_unlock();
    } else if(phase==12)CHECK(r->stop==LQ_STOP_BUDGET&&r->cycles==16&&!cpu->halted&&env->regs[7]==1&&env->v7m.exception==0&&r->pc==BASE+0x62);
    else CHECK(phase==13&&r->stop==LQ_STOP_FAULT&&cpu->halted&&ARM_CPU(cpu)->power_state==PSCI_OFF);
    printf("TCG run row: phase=%u stop=%u cycles=%" PRIu64 " instructions=%" PRIu64 " pc=%u exception=%d\n",phase,r->stop,r->cycles,r->instructions,r->pc,answer.native.exception);
    ++phase;ready=false;
    if(phase==14) {
        for(unsigned i=0;i<7;++i)CHECK(seen[i]);
        done=true;bql_lock();qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);bql_unlock();
    }
    fflush(stdout);return answer.native.exception==EXCP_DEBUG ? EXCP_INTERRUPT : answer.native.exception;
}
int qemu_default_main(void)
{
    int status=qemu_main_loop();qemu_thread_join(&worker);qemu_cleanup(status);CHECK(done);
    printf("TCG run: checks=%u phases=14 stops=7 foreign=1 mmio=1 step=1 service=1 wake=1 lockup=1\n",checks);return status;
}
int(*qemu_main)(void)=qemu_default_main;
int main(int argc,char **argv)
{
    qemu_init(argc,argv);CHECK(first_cpu&&!CPU_NEXT(first_cpu));
    const char *mode=getenv("LQEMU_TCG_RUN_CONTROL");
    control=mode&&!strcmp(mode,"step-as-breakpoint") ? 1 : mode&&!strcmp(mode,"sleep-as-budget") ? 2 :
            mode&&!strcmp(mode,"lockup-as-sleep") ? 3 : mode&&!strcmp(mode,"ignore-request") ? 4 : 0;
    CHECK(lq_tcg_arm_runner_init(&runner,&bridge)==-EINVAL);
    static const uint8_t normal[]={5,0x20,1,0x30,0xfe,0xe7};
    static const uint8_t store[]={8,0x60,0xfe,0xe7},io[]={8,0x68,1,0x30,8,0x60,0xfe,0xe7};
    static const uint8_t wfi[]={0x30,0xbf,0xfe,0xe7},fault[]={0,0xde},handler[]={1,0x37,0x70,0x47};
    CHECK(address_space_write(&address_space_memory,BASE,MEMTXATTRS_UNSPECIFIED,normal,sizeof(normal))==MEMTX_OK);
    CHECK(address_space_write(&address_space_memory,BASE+0x20,MEMTXATTRS_UNSPECIFIED,store,sizeof(store))==MEMTX_OK);
    CHECK(address_space_write(&address_space_memory,BASE+0x40,MEMTXATTRS_UNSPECIFIED,io,sizeof(io))==MEMTX_OK);
    CHECK(address_space_write(&address_space_memory,BASE+0x60,MEMTXATTRS_UNSPECIFIED,wfi,sizeof(wfi))==MEMTX_OK);
    CHECK(address_space_write(&address_space_memory,BASE+0x80,MEMTXATTRS_UNSPECIFIED,fault,sizeof(fault))==MEMTX_OK);
    CHECK(address_space_write(&address_space_memory,BASE+0xa0,MEMTXATTRS_UNSPECIFIED,handler,sizeof(handler))==MEMTX_OK);
    memory_region_init_io(&mmio,NULL,&lq_tcg_host_region_ops,&region,"tcg-run-io",4096);
    memory_region_add_subregion(get_system_memory(),0x60000000,&mmio);
    qemu_event_init(&entered,false);qemu_event_init(&sent,false);
    qemu_thread_create(&worker,"lq-run-request",requester,NULL,QEMU_THREAD_JOINABLE);
    ARM_CPU(first_cpu)->env.thumb=1;vm_start();return qemu_default_main();
}
