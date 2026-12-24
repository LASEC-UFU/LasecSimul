/* Real Xtensa execution on the embedding caller, with no RR CPU thread.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu-main.h"
#include "qemu/main-loop.h"
#include "exec/address-spaces.h"
#include "exec/breakpoint.h"
#include "sysemu/runstate.h"
#include "sysemu/sysemu.h"
#include "target/xtensa/cpu.h"
#include "target/xtensa/cpu_esp32s3.h"
#include "xtensa_direct.h"

static unsigned checks;
#define CHECK(x) do{if(!(x)){fprintf(stderr,"XTENSA check %d: %s\n",__LINE__,#x);abort();}qatomic_inc(&checks);}while(0)
#define MMIO_BASE 0x70000000u
static CPUState *selected;
static LqTcgHostIo io;
static LqTcgXtensaRunner runner;
static MemoryRegion mmio;
static LqTcgHostRegion region;
static unsigned owner_thread,reads,writes,zero_exits;
static uint32_t base,expected_pc,expected_a2=0xdeadbeef;
static uint64_t total,read_cycle,write_cycle;
#include "xtensa-core-fixture.inc"
#include "xtensa-retire-fixture.inc"

static int noop(CPUState *cpu,void *opaque){CHECK(false);return 0;}
static uint32_t host_read(void *opaque,uint32_t address,unsigned size,uint64_t cycle,LqMmioResult *result)
{
    CHECK(qemu_get_thread_id()==owner_thread && current_cpu==selected && bql_locked());
    CHECK(lq_tcg_xtensa_direct_call(selected,noop,NULL)==-EINVAL);
    CHECK(address==MMIO_BASE && size==4 && !reads && !writes);
    read_cycle=cycle;++reads;result->exit=true;return 41;
}
static void host_write(void *opaque,uint32_t address,uint32_t value,unsigned size,uint64_t cycle,LqMmioResult *result)
{
    CHECK(qemu_get_thread_id()==owner_thread && current_cpu==selected && bql_locked());
    CHECK(address==MMIO_BASE && size==4 && value==42 && reads==1 && !writes);
    write_cycle=cycle;++writes;result->exit=true;
}
static int setup(CPUState *cpu,void *opaque)
{
    LqCpuHost host={.mmio_read=host_read,.mmio_write=host_write};
    CHECK(lq_tcg_host_io_init(&io,cpu,&host));
    CHECK(lq_tcg_xtensa_runner_init(&runner,&io)==0);
    CHECK(lq_tcg_host_region_init(&region,&io,MMIO_BASE,0x1000,3));
    memory_region_init_io(&mmio,NULL,&lq_tcg_host_region_ops,&region,"direct-mmio",0x1000);
    memory_region_add_subregion(cpu->memory,MMIO_BASE,&mmio);
    CPUXtensaState *env=&XTENSA_CPU(cpu)->env;
    env->pc=base;env->regs[2]=expected_a2;env->regs[4]=0;
    env->sregs[PS]=0;env->sregs[VECBASE]=base;env->sregs[CPENABLE]=255;
    return 0;
}
static void *foreign(void *opaque)
{
    LqTcgXtensaRunResult value;memset(&value,0x5a,sizeof(value));
    LqTcgXtensaRunResult before=value;
    CHECK(lq_tcg_xtensa_direct_run((LqTcgXtensaRunner *)(uintptr_t)1,17,&value)==-EPERM);
    CHECK(lq_tcg_xtensa_direct_run(&runner,17,&value)==-EPERM && !memcmp(&value,&before,sizeof(value)));
    CHECK(lq_tcg_xtensa_direct_call(selected,noop,NULL)==-EPERM);
    CHECK(lq_tcg_xtensa_owner_request_stop()==-EPERM);
    CHECK(lq_tcg_xtensa_runner_request_exit(&runner));return NULL;
}
static LqTcgXtensaRunResult run(uint64_t budget)
{
    LqTcgXtensaRunResult result;
    for(unsigned retry=0;;++retry) {
        CHECK(retry<16);
        CHECK(lq_tcg_xtensa_direct_run(&runner,budget,&result)==0 && result.has_stop);
        CHECK(!current_cpu && !bql_locked() && !selected->running);
        CHECK(!selected->icount_budget && !selected->icount_extra && !selected->neg.icount_decr.u16.low);
        if(budget && !result.result.cycles && result.result.stop==LQ_STOP_EXIT){++zero_exits;continue;}
        break;
    }
    const char *control=getenv("LQEMU_XTENSA_CONTROL");
    if(control && !strcmp(control,"overshoot"))++result.result.cycles;
    if(control && !strcmp(control,"sleep-as-budget") && result.result.stop==LQ_STOP_SLEEP)result.result.stop=LQ_STOP_BUDGET;
    if(control && !strcmp(control,"step-as-breakpoint") && result.result.stop==LQ_STOP_STEP)result.result.stop=LQ_STOP_BREAKPOINT;
    CHECK(result.result.instructions==result.result.cycles);
    total+=result.result.cycles;CHECK(io.cycles==total);return result;
}
static void oracle(uint64_t n)
{
    for(uint64_t i=0;i<n;++i) {
        if(expected_pc==base){expected_a2=0;expected_pc+=3;}
        else if(expected_pc==base+3){++expected_a2;expected_pc+=3;}
        else {CHECK(expected_pc==base+6);expected_pc=base+3;}
    }
    CHECK(XTENSA_CPU(selected)->env.pc==expected_pc && XTENSA_CPU(selected)->env.regs[2]==expected_a2);
}
static int configure(CPUState *cpu,void *opaque)
{
    unsigned mode=GPOINTER_TO_UINT(opaque);CPUXtensaState *env=&XTENSA_CPU(cpu)->env;
    if(mode==0){env->pc=base+0x20;env->regs[3]=MMIO_BASE;}
    if(mode==1){env->pc=base;CHECK(cpu_breakpoint_insert(cpu,base+3,BP_GDB,NULL)==0);}
    if(mode==2){CHECK(cpu_breakpoint_remove(cpu,base+3,BP_GDB)==0);cpu_single_step(cpu,SSTEP_ENABLE|SSTEP_NOIRQ|SSTEP_NOTIMER);}
    if(mode==3){cpu_single_step(cpu,0);env->pc=base+0x40;}
    if(mode==4){env->sregs[INTENABLE]=1;CHECK(lq_tcg_xtensa_runner_set_irq(&runner,0,true)==0);}
    if(mode==5){CHECK(lq_tcg_xtensa_runner_set_irq(&runner,0,false)==0);CHECK(!(env->sregs[INTSET]&1));}
    if(mode==6){env->pc=base+0x60;((CPUXtensaEsp32s3State *)env->ext)->ACCX=123;}
    return 0;
}
static int close_owner(CPUState *cpu,void *opaque)
{
    unsigned which=cpu==lq_tcg_xtensa_core_cpu(owned[0])?0:1;
    CHECK(lq_tcg_xtensa_core_quiesce(owned[which],&runner)==-EBUSY);
    CHECK(lq_tcg_exit_gate_close(&runner.exit_gate));
    retire_fixture_owner_locked();
    CHECK(lq_tcg_xtensa_owner_stopping() && !lq_tcg_xtensa_owner_retired());return 0;
}
static int test(int argc,char **argv)
{
    owner_thread=qemu_get_thread_id();CHECK(lq_tcg_xtensa_direct_enable()==0);
    CHECK(lq_tcg_xtensa_direct_enable()==-EALREADY);qemu_init(argc,argv);check_graph();
    unsigned which=(unsigned)atoi(getenv("LQEMU_XTENSA_CORE"));CHECK(which<2);
    selected=lq_tcg_xtensa_core_cpu(owned[which]);
    bool s3=!strcmp(getenv("LQEMU_XTENSA_MODEL"),"esp32s3");base=s3?0x40378000:0x40080000;expected_pc=base;
    FILE *file=fopen(getenv("LQEMU_XTENSA_CODE"),"rb");CHECK(file);
    uint8_t code[1024];size_t size=fread(code,1,sizeof(code),file);fclose(file);CHECK(size>0x303 && size<sizeof(code));
    CHECK(address_space_write(selected->as,base,MEMTXATTRS_UNSPECIFIED,code,size)==MEMTX_OK);
    for(unsigned i=0;i<2;++i) {
        CPUState *cpu=lq_tcg_xtensa_core_cpu(owned[i]);
        CHECK(cpu->thread_id==owner_thread && qemu_cpu_is_self(cpu) && cpu->created);
        xtensa_runstall(&XTENSA_CPU(cpu)->env,cpu!=selected);
    }
    vm_start();bql_unlock();CHECK(lq_tcg_xtensa_direct_call(selected,setup,NULL)==0);
    QemuThread other;qemu_thread_create(&other,"direct-refusal",foreign,NULL,QEMU_THREAD_JOINABLE);qemu_thread_join(&other);
    LqTcgXtensaRunResult result;CHECK(lq_tcg_xtensa_direct_run(&runner,17,&result)==0);
    CHECK(result.has_stop && result.result.stop==LQ_STOP_EXIT && !result.result.cycles);oracle(0);
    const uint64_t budgets[]={0,1,2,3,7,31,255,65535,65536,70001};
    for(unsigned i=0;i<G_N_ELEMENTS(budgets);++i) {
        result=run(budgets[i]);if(!budgets[i])CHECK(!result.result.cycles);
        CHECK(result.result.cycles==budgets[i] && result.result.stop==LQ_STOP_BUDGET);oracle(budgets[i]);
        printf("XTENSA row budget=%"PRIu64" pc=%u a2=%u\n",budgets[i],result.result.pc,expected_a2);
    }
    CHECK(lq_tcg_xtensa_direct_call(selected,configure,GUINT_TO_POINTER(0))==0);
    result=run(17);CHECK(result.result.stop==LQ_STOP_EXIT && result.result.cycles==1);
    result=run(17);CHECK(result.result.stop==LQ_STOP_EXIT && result.result.cycles==2);
    CHECK(reads==1 && writes==1 && read_cycle==201371 && write_cycle==201373);
    CHECK(lq_tcg_xtensa_direct_call(selected,configure,GUINT_TO_POINTER(1))==0);
    result=run(17);CHECK(result.result.stop==LQ_STOP_BREAKPOINT && result.result.cycles==1 && result.result.pc==base+3);
    CHECK(lq_tcg_xtensa_direct_call(selected,configure,GUINT_TO_POINTER(2))==0);
    result=run(17);CHECK(result.result.stop==LQ_STOP_STEP);CHECK(result.result.cycles==1 && result.result.pc==base+6);
    CHECK(lq_tcg_xtensa_direct_call(selected,configure,GUINT_TO_POINTER(3))==0);
    if(s3) {
        CHECK(lq_tcg_xtensa_direct_call(selected,configure,GUINT_TO_POINTER(6))==0);
        result=run(1);CHECK(result.result.cycles==1 && !((CPUXtensaEsp32s3State *)XTENSA_CPU(selected)->env.ext)->ACCX);
        CHECK(lq_tcg_xtensa_direct_call(selected,configure,GUINT_TO_POINTER(3))==0);
    }
    result=run(17);CHECK(result.result.stop==LQ_STOP_SLEEP);CHECK(result.result.cycles==1 && result.result.pc==base+0x43);
    CHECK(lq_tcg_xtensa_direct_call(selected,configure,GUINT_TO_POINTER(4))==0);
    result=run(1);CHECK(result.result.cycles==1 && result.result.pc==base+0x303 && XTENSA_CPU(selected)->env.regs[4]==1);
    CHECK(XTENSA_CPU(selected)->env.sregs[EPC1]==base+0x43);
    CHECK(lq_tcg_xtensa_direct_call(selected,configure,GUINT_TO_POINTER(5))==0);
    puts("XTENSA IRQ wake=1 handler=1 epc=preserved level=cleared");
    printf("XTENSA DIRECT PASS model=%s cycles=%"PRIu64" read=%"PRIu64" write=%"PRIu64" callbacks=2 zeroExits=%u\n",getenv("LQEMU_XTENSA_MODEL"),total,read_cycle,write_cycle,zero_exits);
    bql_lock();retire_fixture_begin();bql_unlock();
    CHECK(lq_tcg_xtensa_direct_call(selected,close_owner,NULL)==0);
    CHECK(lq_tcg_xtensa_owner_retired() && !current_cpu && !bql_locked());
    CHECK(lq_tcg_xtensa_direct_call(selected,noop,NULL)==-EBUSY);
    CHECK(!lq_tcg_xtensa_runner_request_exit(&runner));
    bql_lock();retire_fixture_host();bql_unlock();
    printf("XTENSA DIRECT END driver=%s rrThreads=0 callbacksOnCaller=2 checks=%u\n",getenv("LQEMU_XTENSA_DRIVER_THREAD"),qatomic_read(&checks));
    return 0;
}
int qemu_default_main(void){return 0;}
int (*qemu_main)(void)=qemu_default_main;
static struct {int argc;char **argv;} arguments;
static void *worker(void *opaque)
{
    rcu_register_thread();int status=test(arguments.argc,arguments.argv);rcu_unregister_thread();return GINT_TO_POINTER(status);
}
int main(int argc,char **argv)
{
    arguments.argc=argc;arguments.argv=argv;
    const char *driver=getenv("LQEMU_XTENSA_DRIVER_THREAD");
    if(driver && !strcmp(driver,"worker")) {
        QemuThread thread;qemu_thread_create(&thread,"embedding-owner",worker,NULL,QEMU_THREAD_JOINABLE);
        return GPOINTER_TO_INT(qemu_thread_join(&thread));
    }
    return test(argc,argv);
}
