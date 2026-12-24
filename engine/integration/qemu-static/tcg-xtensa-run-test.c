/* Real LX6/LX7 prepared slices, separate processes for each core.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu-main.h"
#include "target/xtensa/cpu.h"
#include "target/xtensa/cpu_esp32s3.h"
#include "exec/address-spaces.h"
#include "qemu/main-loop.h"
#include "exec/breakpoint.h"
#include "sysemu/runstate.h"
#include "sysemu/sysemu.h"
#include "sysemu/cpu-timers.h"
#include "xtensa_run.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"XTENSA check %d: %s\n",__LINE__,#x); abort(); } ++checks; } while (0)
#define MMIO_BASE 0x70000000u
static const uint64_t budgets[] = {0,1,2,3,7,31,255,65535,65536,70001};
static unsigned checks,stage,calls,executes,reads,writes;
static uint64_t delivered,total,last_access;
static uint64_t maximum_granted,maximum_slots,read_cycle[2],write_cycle[2];
static uint32_t base,expected_pc,expected_a2=0xdeadbeef,written;
static CPUState *selected;
static LqTcgHostIo io;
static LqTcgXtensaRunner runner;
static MemoryRegion mmio;
static LqTcgHostRegion region;
static bool initialized,contexts,pending,clamped,debugged,mapped,tied,slept,done;
static unsigned io_exit_phase;
int __real_tcg_cpu_exec(CPUState *);
int __wrap_tcg_cpu_exec(CPUState *);
#ifdef LQEMU_XTENSA_CORE_PROBE
#include "xtensa-core-fixture.inc"
#endif
#ifdef LQEMU_XTENSA_IMAGE_EXPERIMENT
#include "xtensa-firmware-fixture.inc"
#endif
#ifdef LQEMU_XTENSA_RETIRE_EXPERIMENT
#include "xtensa-retire-fixture.inc"
#endif
int __real_lq_tcg_xtensa_run_prepared(LqTcgXtensaRunner *,uint64_t,int (*)(CPUState *),LqTcgXtensaRunResult *);
int __wrap_lq_tcg_xtensa_run_prepared(LqTcgXtensaRunner *,uint64_t,int (*)(CPUState *),LqTcgXtensaRunResult *);
int __wrap_lq_tcg_xtensa_run_prepared(LqTcgXtensaRunner *context,uint64_t limit,
                                   int (*fn)(CPUState *),LqTcgXtensaRunResult *result)
{
    int status=__real_lq_tcg_xtensa_run_prepared(context,limit,fn,result);
    const char *control=getenv("LQEMU_XTENSA_CONTROL");
    if(!status && control) {
        if(!strcmp(control,"overshoot"))++result->result.cycles;
        if(!strcmp(control,"sleep-as-budget") && result->result.stop==LQ_STOP_SLEEP)
            result->result.stop=LQ_STOP_BUDGET;
        if(!strcmp(control,"step-as-breakpoint") && result->result.stop==LQ_STOP_STEP)
            result->result.stop=LQ_STOP_BREAKPOINT;
    }
    return status;
}

static uint32_t host_read(void *o,uint32_t address,unsigned size,uint64_t cycle,LqMmioResult *result)
{
    CHECK(address==MMIO_BASE && size==4 && reads<2 && writes==reads);
    CHECK(cycle>=last_access);last_access=cycle;read_cycle[reads++]=cycle;
    if(reads==2)result->exit=true;
    return 41;
}
static void host_write(void *o,uint32_t address,uint32_t value,unsigned size,uint64_t cycle,LqMmioResult *result)
{
    CHECK(address==MMIO_BASE && size==4 && reads==writes+1 && writes<2);
    CHECK(cycle>last_access);last_access=cycle;write_cycle[writes++]=cycle;written=value;
}
static int execute(CPUState *cpu)
{
    ++executes;
    return __real_tcg_cpu_exec(cpu);
}
static int service(CPUState *cpu)
{
    return EXCP_ATOMIC;
}
static void *foreign(void *opaque)
{
    LqTcgXtensaRunResult result;memset(&result,0x5a,sizeof(result));
    LqTcgXtensaRunResult unchanged=result;
    if(lq_tcg_xtensa_run_prepared(&runner,1,execute,&result)!=-EINVAL ||
       memcmp(&result,&unchanged,sizeof(result)))return (void *)1;
    if(lq_tcg_xtensa_runner_set_irq(&runner,0,true)!=-EINVAL)return (void *)3;
    return lq_tcg_xtensa_runner_request_exit(&runner)?NULL:(void *)2;
}
static void oracle(uint64_t slots)
{
    for(uint64_t i=0;i<slots;++i) {
        if(expected_pc==base){expected_a2=0;expected_pc+=3;}
        else if(expected_pc==base+3){++expected_a2;expected_pc+=3;}
        else {CHECK(expected_pc==base+6);expected_pc=base+3;}
    }
    CHECK(XTENSA_CPU(selected)->env.pc==expected_pc);
    CHECK(XTENSA_CPU(selected)->env.regs[2]==expected_a2);
}
static void retire(void)
{
    bql_lock();
    CHECK(lq_tcg_exit_gate_close(&runner.exit_gate));
    CHECK(!lq_tcg_xtensa_runner_request_exit(&runner));
#ifndef LQEMU_XTENSA_RETIRE_EXPERIMENT
    CHECK(lq_tcg_exit_gate_detach(&runner.exit_gate));
#endif
    bql_unlock();
}
int __wrap_tcg_cpu_exec(CPUState *cpu)
{
#ifdef LQEMU_XTENSA_IMAGE_EXPERIMENT
    if(firmware_mode)return firmware_execute(cpu);
#endif
    if(done)return EXCP_INTERRUPT;
    if(cpu!=selected) {
        CHECK(cpu->halted && XTENSA_CPU(cpu)->env.runstall);
        uint32_t pc=XTENSA_CPU(cpu)->env.pc;
        int exception=__real_tcg_cpu_exec(cpu);
        CHECK(XTENSA_CPU(cpu)->env.pc==pc && cpu->halted);
        return exception;
    }
    CHECK(++calls<10000);
    if(!initialized) {
        LqCpuHost host={.mmio_read=host_read,.mmio_write=host_write};
        bql_lock();
        CHECK(lq_tcg_host_io_init(&io,cpu,&host));
        CHECK(lq_tcg_xtensa_runner_init(&runner,&io)==0);
        CHECK(lq_tcg_host_region_init(&region,&io,MMIO_BASE,0x1000,LQ_ACCESS_READ|LQ_ACCESS_WRITE));
        memory_region_init_io(&mmio,NULL,&lq_tcg_host_region_ops,&region,"xtensa-slice-mmio",0x1000);
        memory_region_add_subregion(cpu->memory,MMIO_BASE,&mmio);
        bql_unlock();initialized=true;
    }
    LqTcgXtensaRunResult result;
    if(!contexts) {
        memset(&result,0x5a,sizeof(result));LqTcgXtensaRunResult unchanged=result;
        int64_t budget=cpu->icount_budget,extra=cpu->icount_extra;
        uint16_t low=cpu->neg.icount_decr.u16.low;unsigned before=executes;
        CHECK(lq_tcg_xtensa_run_prepared(NULL,1,execute,&result)==-EINVAL);
        CHECK(lq_tcg_xtensa_run_prepared(&runner,1,NULL,&result)==-EINVAL);
        CHECK(lq_tcg_xtensa_run_prepared(&runner,1,execute,NULL)==-EINVAL);
        bql_lock();CHECK(lq_tcg_xtensa_run_prepared(&runner,1,execute,&result)==-EINVAL);bql_unlock();
        CHECK(lq_tcg_xtensa_runner_set_irq(&runner,0,true)==-EINVAL);
        bql_lock();uint32_t irq=XTENSA_CPU(cpu)->env.sregs[INTSET];
        CHECK(lq_tcg_xtensa_runner_set_irq(&runner,UINT_MAX,true)==-EINVAL);
        CHECK(XTENSA_CPU(cpu)->env.sregs[INTSET]==irq);bql_unlock();
        ++cpu->icount_extra;CHECK(lq_tcg_xtensa_run_prepared(&runner,1,execute,&result)==-EINVAL);--cpu->icount_extra;
        CHECK(!memcmp(&result,&unchanged,sizeof(result)) && executes==before && !io.cycles);
        CHECK(cpu->icount_budget==budget && cpu->icount_extra==extra && cpu->neg.icount_decr.u16.low==low);
        contexts=true;
    }
    if(!pending) {
        QemuThread thread;void *thread_result;
        qemu_thread_create(&thread,"xtensa-exit",foreign,NULL,QEMU_THREAD_JOINABLE);
        thread_result=qemu_thread_join(&thread);CHECK(!thread_result);
        CHECK(lq_tcg_xtensa_run_prepared(&runner,17,service,&result)==1);
        CHECK(!result.has_stop && result.native.exception==EXCP_ATOMIC && !result.result.cycles);
        CHECK(qatomic_read(&runner.exit_requested)==1 && !io.cycles);
        CHECK(lq_tcg_xtensa_run_prepared(&runner,17,execute,&result)==0);
        CHECK(result.has_stop && result.result.stop==LQ_STOP_EXIT && !result.result.cycles && !result.result.instructions);
        oracle(0);pending=true;return result.native.exception;
    }
    if(stage<ARRAY_SIZE(budgets)) {
        unsigned before=executes;
        uint64_t limit=budgets[stage]-delivered;
        CHECK(lq_tcg_xtensa_run_prepared(&runner,limit,execute,&result)==0 && result.has_stop);
        CHECK(result.native.granted<=limit && result.native.slots<=result.native.granted);
        CHECK(result.result.cycles==result.native.slots && result.result.instructions==result.native.slots);
        maximum_granted=MAX(maximum_granted,result.native.granted);
        maximum_slots=MAX(maximum_slots,result.native.slots);
        if(!limit)CHECK(executes==before && !result.result.cycles);
        oracle(result.result.cycles);delivered+=result.result.cycles;total+=result.result.cycles;
        CHECK(io.cycles==total);
        if(delivered==budgets[stage]) {
            printf("XTENSA row budget=%" PRIu64 " pc=%u a2=%u\n",budgets[stage],expected_pc,expected_a2);
            fflush(stdout);delivered=0;++stage;
        }
    } else if(!clamped) {
        CHECK(cpu->icount_budget>=3);cpu->icount_budget=3;cpu->neg.icount_decr.u16.low=3;cpu->icount_extra=0;
        CHECK(lq_tcg_xtensa_run_prepared(&runner,UINT64_MAX,execute,&result)==0);
        CHECK(result.native.granted==3 && result.result.cycles==3);oracle(3);total+=3;clamped=true;
    } else if(!debugged) {
        CPUXtensaState *env=&XTENSA_CPU(cpu)->env;
        bql_lock();CHECK(cpu_breakpoint_insert(cpu,base+3,BP_GDB,NULL)==0);bql_unlock();
        CHECK(lq_tcg_xtensa_run_prepared(&runner,16,execute,&result)==0);
        CHECK(result.has_stop && result.result.stop==LQ_STOP_BREAKPOINT && result.result.pc==base+3);
        CHECK(result.result.cycles<=1);oracle(result.result.cycles);total+=result.result.cycles;
        bql_lock();CHECK(cpu_breakpoint_remove(cpu,base+3,BP_GDB)==0);
        cpu_single_step(cpu,SSTEP_ENABLE|SSTEP_NOIRQ|SSTEP_NOTIMER);bql_unlock();
        CHECK(lq_tcg_xtensa_run_prepared(&runner,16,execute,&result)==0);
        CHECK(result.has_stop && result.result.stop==LQ_STOP_STEP && result.result.cycles==1);
        oracle(1);++total;
        bql_lock();cpu_single_step(cpu,0);bql_unlock();
        CHECK(env->pc==base+6);debugged=true;
    } else if(!mapped) {
        XTENSA_CPU(cpu)->env.pc=base+0x20;XTENSA_CPU(cpu)->env.regs[3]=MMIO_BASE;
        CHECK(lq_tcg_xtensa_run_prepared(&runner,8,execute,&result)==0);
        CHECK(result.result.cycles==8 && reads==1 && writes==1 && written==42);
        CHECK(result.result.pc==base+0x29 && XTENSA_CPU(cpu)->env.regs[2]==42);
        total+=8;mapped=true;
    } else if(io_exit_phase<2) {
        if(!io_exit_phase) {
            XTENSA_CPU(cpu)->env.pc=base+0x20;
            CHECK(lq_tcg_xtensa_run_prepared(&runner,16,execute,&result)==0);
            CHECK(result.has_stop && result.result.stop==LQ_STOP_EXIT && result.result.cycles==1);
            CHECK(result.result.pc==base+0x23 && reads==2 && writes==1);
        } else {
            CHECK(lq_tcg_xtensa_run_prepared(&runner,2,execute,&result)==0);
            CHECK(result.has_stop && result.result.stop==LQ_STOP_BUDGET && result.result.cycles==2);
            CHECK(result.result.pc==base+0x29 && reads==2 && writes==2 && written==42);
        }
        total+=result.result.cycles;++io_exit_phase;
    } else if(!tied) {
        CPUXtensaEsp32s3State *ext=XTENSA_CPU(cpu)->env.ext;
        CHECK(ext && !((uintptr_t)ext&15));ext->ACCX=0x123456789;
        ext->Q[3].u64[0]=0x123456789abcdef0;
        XTENSA_CPU(cpu)->env.pc=base+0x60;
        CHECK(lq_tcg_xtensa_run_prepared(&runner,1,execute,&result)==0);
        CHECK(result.has_stop && result.result.cycles==1 && result.result.instructions==1);
        CHECK(!ext->ACCX && ext->Q[3].u64[0]==UINT64_C(0x123456789abcdef0));
        ++total;tied=true;
        printf("XTENSA TIE accx=0 q3=preserved pc=%u\n",result.result.pc);
    } else if(!slept) {
        XTENSA_CPU(cpu)->env.pc=base+0x40;
        CHECK(lq_tcg_xtensa_run_prepared(&runner,16,execute,&result)==0);
        CHECK(result.has_stop && result.result.stop==LQ_STOP_SLEEP && result.result.cycles==1);
        CHECK(cpu->halted && result.result.pc==base+0x43);total+=1;slept=true;
        CHECK(io.cycles==total);
#ifdef LQEMU_XTENSA_CORE_PROBE
        CPUXtensaState *env=&XTENSA_CPU(cpu)->env;
        CHECK(env->config->extint[0]==0 && env->config->interrupt[0].level==1);
        CHECK(env->config->exception_vector[EXC_KERNEL]-env->config->vecbase==0x300);
        bql_lock();env->sregs[INTENABLE]=1;
        CHECK(lq_tcg_xtensa_runner_set_irq(&runner,0,true)==0);
        CHECK(env->sregs[INTSET]&1);bql_unlock();
#else
        retire();done=true;
        qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);
#endif
    } else {
#ifdef LQEMU_XTENSA_CORE_PROBE
        CHECK(lq_tcg_xtensa_run_prepared(&runner,1,execute,&result)==0 && result.has_stop);
        if(!result.result.cycles)return result.native.exception;
        CPUXtensaState *env=&XTENSA_CPU(cpu)->env;
        CHECK(result.result.cycles==1 && result.result.instructions==1 && !cpu->halted);
        CHECK(env->regs[4]==1 && env->pc==base+0x303 && env->sregs[EPC1]==base+0x43);
        CHECK(env->sregs[EXCCAUSE]==LEVEL1_INTERRUPT_CAUSE);
        bql_lock();CHECK(lq_tcg_xtensa_runner_set_irq(&runner,0,false)==0);
        CHECK(!(env->sregs[INTSET]&1));bql_unlock();
        ++total;CHECK(io.cycles==total);retire();done=true;
        puts("XTENSA IRQ wake=1 handler=1 epc=preserved level=cleared");
#ifdef LQEMU_XTENSA_RETIRE_EXPERIMENT
        retire_fixture_owner();
#endif
        qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);
#else
        CHECK(false);
#endif
    }
    /* This fixture consumes the debug stop as a future checked caller would.
     * Do not forward it to the legacy RR/GDB server: no GDB server was opened.
     * The matching native icount process_data still runs in RR. */
    return result.native.exception==EXCP_DEBUG?EXCP_INTERRUPT:result.native.exception;
}
int qemu_default_main(void)
{
    int status=qemu_main_loop();
#ifdef LQEMU_XTENSA_RETIRE_EXPERIMENT
    retire_fixture_host();
#endif
    qemu_cleanup(status);
#ifdef LQEMU_XTENSA_IMAGE_EXPERIMENT
    if(firmware_mode){CHECK(firmware_done);puts("XTENSA FIRMWARE PASS");return status;}
#endif
    CHECK(done && contexts && pending && clamped && debugged && mapped && tied && slept &&
          io_exit_phase==2 && stage==ARRAY_SIZE(budgets));
    CHECK(maximum_granted>=65536 && maximum_slots>=65536);
    printf("XTENSA PASS model=%s stages=%u cycles=%" PRIu64 " reads=%u writes=%u checks=%u\n",
        getenv("LQEMU_XTENSA_MODEL"),stage,total,reads,writes,checks);
    printf("XTENSA MMIO read0=%" PRIu64 " write0=%" PRIu64 " read1=%" PRIu64 " write1=%" PRIu64 "\n",
        read_cycle[0],write_cycle[0],read_cycle[1],write_cycle[1]);
    printf("XTENSA refill granted=%" PRIu64 " slots=%" PRIu64 "\n",maximum_granted,maximum_slots);
    return status;
}
int (*qemu_main)(void)=qemu_default_main;
int main(int argc,char **argv)
{
    qemu_init(argc,argv);
#ifdef LQEMU_XTENSA_CORE_PROBE
    check_graph();
#endif
    unsigned wanted=(unsigned)atoi(getenv("LQEMU_XTENSA_CORE"));
    CHECK(wanted<=1 && first_cpu && CPU_NEXT(first_cpu) && !CPU_NEXT(CPU_NEXT(first_cpu)));
    selected=wanted?CPU_NEXT(first_cpu):first_cpu;
    base=!strcmp(getenv("LQEMU_XTENSA_MODEL"),"esp32")?0x40080000u:0x40378000u;
    expected_pc=base;
#ifdef LQEMU_XTENSA_IMAGE_EXPERIMENT
    if(getenv("LQEMU_XTENSA_PLAN")){firmware_setup();vm_start();return qemu_default_main();}
#endif
    FILE *file=fopen(getenv("LQEMU_XTENSA_CODE"),"rb");CHECK(file);
    uint8_t code[1024];size_t size=fread(code,1,sizeof(code),file);CHECK(size>0x303 && size<sizeof(code));fclose(file);
    CHECK(address_space_write(selected->as,base,MEMTXATTRS_UNSPECIFIED,code,size)==MEMTX_OK);
    CPUState *cpu;
    CPU_FOREACH(cpu) {
        xtensa_runstall(&XTENSA_CPU(cpu)->env,cpu!=selected);
        if(cpu==selected) {
            cpu->halted=false;XTENSA_CPU(cpu)->env.pc=base;
            XTENSA_CPU(cpu)->env.regs[2]=expected_a2;
            XTENSA_CPU(cpu)->env.regs[4]=0;
            XTENSA_CPU(cpu)->env.sregs[PS]=0;
            XTENSA_CPU(cpu)->env.sregs[VECBASE]=base;
            XTENSA_CPU(cpu)->env.sregs[CPENABLE]=0xff;
        }
    }
    tied=strcmp(getenv("LQEMU_XTENSA_MODEL"),"esp32s3")!=0;
#ifdef LQEMU_XTENSA_RETIRE_EXPERIMENT
    retire_fixture_begin();
#endif
    vm_start();return qemu_default_main();
}
