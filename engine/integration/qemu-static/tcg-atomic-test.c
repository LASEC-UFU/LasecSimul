/* Real exclusive instructions and native stop-the-world fallback, one CPU.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu-main.h"
#include "target/arm/cpu.h"
#include "exec/address-spaces.h"
#include "exec/translation-block.h"
#include "accel/tcg/tcg-accel-ops.h"
#include "qemu/main-loop.h"
#include "qemu/thread.h"
#include "sysemu/cpu-timers.h"
#include "sysemu/runstate.h"
#include "sysemu/sysemu.h"
#include "arm_run.h"

#define BASE 0x20001000u
#define IO 0x60000000u
static LqTcgHostIo bridge;
static LqTcgHostRegion region;
static LqTcgArmRunner runner;
static MemoryRegion mmio;
static QemuThread worker;
static QemuEvent entered,sent;
static unsigned checks,calls,phase,reads,writes,entries,exclusive_writes;
static uint32_t cell=16;
static uint64_t raw_baseline;
static bool initialized,ready,done;
static unsigned control;
#define CHECK(x) do { if(!(x)){fprintf(stderr,"TCG atomic check %d: %s\n",__LINE__,#x);abort();}++checks;}while(0)
int __real_tcg_cpu_exec(CPUState *);
int __wrap_tcg_cpu_exec(CPUState *);
void __real_cpu_exec_step_atomic(CPUState *);
void __wrap_cpu_exec_step_atomic(CPUState *);
bool __real_lq_tcg_arm_runner_request_exit(LqTcgArmRunner *);
bool __wrap_lq_tcg_arm_runner_request_exit(LqTcgArmRunner *);
int __real_lq_tcg_arm_run_resolved(LqTcgArmRunner *,uint64_t,int(*)(CPUState *),LqTcgArmRunResult *);
int __wrap_lq_tcg_arm_run_resolved(LqTcgArmRunner *,uint64_t,int(*)(CPUState *),LqTcgArmRunResult *);

void __wrap_cpu_exec_step_atomic(CPUState *cpu)
{
    if(control==1) {puts("TCG atomic fault: fallback discarded");fflush(stdout);cpu_exit(cpu);return;}
    if(control==4) {
        puts("TCG atomic fault: exclusive context bypassed");fflush(stdout);
        cpu->tcg_cflags&=~CF_PARALLEL;cpu->cflags_next_tb=-1;
        __real_tcg_cpu_exec(cpu);return;
    }
    __real_cpu_exec_step_atomic(cpu);
}
bool __wrap_lq_tcg_arm_runner_request_exit(LqTcgArmRunner *context)
{
    if(control==2) {puts("TCG atomic fault: exit discarded");fflush(stdout);return true;}
    return __real_lq_tcg_arm_runner_request_exit(context);
}
int __wrap_lq_tcg_arm_run_resolved(LqTcgArmRunner *context,uint64_t budget,int(*execute)(CPUState *),LqTcgArmRunResult *result)
{
    int status=__real_lq_tcg_arm_run_resolved(context,budget,execute,result);
    if(!status&&phase==1&&control==3) {
        result->result.cycles=result->result.instructions=0;
        puts("TCG atomic fault: accounting discarded");fflush(stdout);
    }
    return status;
}

static uint32_t read_host(void *o,uint32_t address,unsigned size,uint64_t cycle,LqMmioResult *r)
{
    CHECK(o==&runner&&address==IO&&size==4);
    uint64_t expected=phase==0 ? (reads ? 2 : 0) : phase==1 ? (reads ? 5 : 3) :
                      phase==2 ? 6 : phase==3 ? 8 : phase==4 ? (reads ? 11 : 9) : phase==5 ? 11 : (reads ? 14 : 12);
    CHECK(cycle==expected);
    if(phase==0&&!reads) {
        LqTcgArmRunResult refused={0};refused.native.exception=-123;
        CHECK(lq_tcg_arm_run_resolved(&runner,1,__real_tcg_cpu_exec,&refused)==-EINVAL);
        CHECK(refused.native.exception==-123);
    }
    ++reads;return cell;
}
static void write_host(void *o,uint32_t address,uint32_t value,unsigned size,uint64_t cycle,LqMmioResult *r)
{
    CHECK(o==&runner&&address==IO&&size==4&&value==17);++writes;
    static const uint64_t cycles[]={2,5,8,8,11,11,14};CHECK(phase<7&&cycle==cycles[phase]);
    if(phase) {CHECK(cpu_in_exclusive_context(bridge.cpu));++exclusive_writes;}
    cell=value;r->exit=phase==6;
}
static void *requester(void *o)
{
    qemu_event_wait(&entered);
    CHECK(!qemu_cpu_is_self(bridge.cpu)&&!qatomic_read(&bridge.cpu->running));
    CHECK(lq_tcg_arm_runner_request_exit(&runner));qemu_event_set(&sent);return NULL;
}
static int observe(CPUState *cpu)
{
    int exception=__real_tcg_cpu_exec(cpu);
    if(exception==EXCP_ATOMIC) {
        ++entries;
        printf("TCG atomic native: phase=%u pc=%u left=%" PRIu64 "\n",phase,ARM_CPU(cpu)->env.regs[15],
               cpu->neg.icount_decr.u16.low+(uint64_t)cpu->icount_extra);fflush(stdout);
        if(phase==4){qemu_event_set(&entered);qemu_event_wait(&sent);}
    }
    return exception;
}
static int unknown_service(CPUState *cpu){return 0x10080;}
int __wrap_tcg_cpu_exec(CPUState *cpu)
{
    if(done)return EXCP_INTERRUPT;
    CHECK(++calls<1000);bql_lock();
    if(!initialized) {
        LqCpuHost host={&runner,read_host,write_host};
        CHECK(lq_tcg_host_io_init(&bridge,cpu,&host));CHECK(lq_tcg_host_region_init(&region,&bridge,IO,4096,3));
        CHECK(lq_tcg_arm_runner_init(&runner,&bridge)==0);initialized=true;
    }
    if(!ready) {
        if(phase!=3&&phase!=5) {
            ARM_CPU(cpu)->env.regs[15]=BASE;ARM_CPU(cpu)->env.regs[1]=IO;
            ARM_CPU(cpu)->env.regs[2]=0xdeadbeef;cell=16;reads=writes=0;
        }
        tcg_cpu_init_cflags(cpu,phase!=0);CHECK(tcg_cflags_has(cpu,CF_PARALLEL)==(phase!=0));
        ready=true;
    }
    bql_unlock();
    LqTcgArmRunResult answer;
    uint64_t budget=phase==2 ? 2 : phase==3||phase==5 ? 1 : phase==6 ? 8 : 3;
    unsigned before=entries;
    CHECK(lq_tcg_arm_run_resolved(&runner,budget,phase==7 ? unknown_service : observe,&answer)==(phase==7 ? 1 : 0));
    LqRunResult *r=&answer.result;
    if(r->stop==LQ_STOP_EXIT&&!r->cycles&&phase!=7)return answer.native.exception;
    printf("TCG atomic observation: phase=%u valid=%u stop=%u cycles=%" PRIu64 " services=%" PRIu64 " cell=%u writes=%u\n",
           phase,answer.has_stop,r->stop,r->cycles,answer.atomic_services,cell,writes);fflush(stdout);
    if(phase==7)CHECK(!answer.has_stop&&answer.native.exception==0x10080&&!r->cycles&&!answer.atomic_services);
    else {
        CHECK(answer.has_stop&&r->cycles<=budget&&r->instructions==r->cycles);
        if(phase==0)CHECK(r->stop==LQ_STOP_BUDGET&&r->cycles==3&&!answer.atomic_services&&entries==before&&cell==17&&writes==1);
        else if(phase==2)CHECK(r->stop==LQ_STOP_BUDGET&&r->cycles==2&&!answer.atomic_services&&entries==before&&cell==16&&!writes&&r->pc==BASE+6);
        else if(phase==4)CHECK(r->stop==LQ_STOP_EXIT&&r->cycles==2&&!answer.atomic_services&&entries>before&&cell==16&&!writes&&r->pc==BASE+6);
        else {
            CHECK(answer.atomic_services&&entries>before&&cell==17&&writes==1&&r->pc==BASE+10&&ARM_CPU(cpu)->env.regs[2]==0);
            CHECK(r->stop==(phase==6 ? LQ_STOP_EXIT : LQ_STOP_BUDGET));
            CHECK(r->cycles==(phase==3||phase==5 ? 1 : 3));
        }
    }
    printf("TCG atomic row: phase=%u valid=%u stop=%u cycles=%" PRIu64 " instructions=%" PRIu64 " services=%" PRIu64 " cell=%u writes=%u pc=%u\n",
           phase,answer.has_stop,r->stop,r->cycles,r->instructions,answer.atomic_services,cell,writes,r->pc);fflush(stdout);
    ready=false;
    if(++phase==8) {
        CHECK(exclusive_writes==4);done=true;bql_lock();qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);bql_unlock();
    }
    return answer.native.exception==0x10080 ? EXCP_INTERRUPT : answer.native.exception;
}
int qemu_default_main(void)
{
    int status=qemu_main_loop();qemu_thread_join(&worker);
    CHECK((uint64_t)icount_get_raw()-raw_baseline==15);qemu_cleanup(status);CHECK(done);
    printf("TCG atomic: checks=%u phases=8 serial=1 native_fallback=1 budget=1 deferred_exit=1 resume=1 mmio_exit=1 exclusive_writes=4 instructions=15 unknown_service=1\n",checks);return status;
}
int(*qemu_main)(void)=qemu_default_main;
int main(int argc,char **argv)
{
    qemu_init(argc,argv);CHECK(first_cpu&&!CPU_NEXT(first_cpu));
    const char *mode=getenv("LQEMU_TCG_ATOMIC_CONTROL");
    control=mode&&!strcmp(mode,"drop-step") ? 1 : mode&&!strcmp(mode,"ignore-exit") ? 2 :
            mode&&!strcmp(mode,"drop-accounting") ? 3 : mode&&!strcmp(mode,"outside-exclusive") ? 4 : 0;
    /* Assembled Cortex-M4: ldrex r0,[r1]; adds r0,#1; strex r2,r0,[r1]; b . */
    static const uint8_t code[]={0x51,0xe8,0,0x0f,1,0x30,0x41,0xe8,0,2,0xfe,0xe7};
    CHECK(address_space_write(&address_space_memory,BASE,MEMTXATTRS_UNSPECIFIED,code,sizeof(code))==MEMTX_OK);
    memory_region_init_io(&mmio,NULL,&lq_tcg_host_region_ops,&region,"tcg-atomic-cell",4096);
    memory_region_add_subregion(get_system_memory(),IO,&mmio);
    qemu_event_init(&entered,false);qemu_event_init(&sent,false);qemu_thread_create(&worker,"lq-atomic-exit",requester,NULL,QEMU_THREAD_JOINABLE);
    ARM_CPU(first_cpu)->env.thumb=1;raw_baseline=(uint64_t)icount_get_raw();vm_start();return qemu_default_main();
}
