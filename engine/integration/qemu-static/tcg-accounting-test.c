/* Separate native instruction counts from virtual idle advances.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu-main.h"
#include "target/arm/cpu.h"
#include "exec/address-spaces.h"
#include "qemu/main-loop.h"
#include "sysemu/cpu-timers.h"
#include "sysemu/runstate.h"
#include "sysemu/sysemu.h"
#include "prepared_run.h"

#define BASE 0x20001000u
static MemoryRegion mmio;
static unsigned checks,calls,phase,reads;
static uint64_t slots,instructions,raw_baseline;
static bool done,ready;
static unsigned control;
#define CHECK(x) do { if(!(x)){fprintf(stderr,"TCG accounting check %d: %s\n",__LINE__,#x);abort();}++checks;}while(0)
int __real_tcg_cpu_exec(CPUState *);
int __wrap_tcg_cpu_exec(CPUState *);
bool __real_lq_tcg_run_prepared(CPUState *,uint64_t,int(*)(CPUState *),LqTcgPreparedResult *);
bool __wrap_lq_tcg_run_prepared(CPUState *,uint64_t,int(*)(CPUState *),LqTcgPreparedResult *);

bool __wrap_lq_tcg_run_prepared(CPUState *cpu,uint64_t limit,int(*execute)(CPUState *),LqTcgPreparedResult *result)
{
    bool ok=__real_lq_tcg_run_prepared(cpu,limit,execute,result);
    if(ok&&control) {
        result->instructions=control==1 ? result->slots : 0;
        puts("TCG accounting fault: instruction counter replaced");fflush(stdout);
    }
    return ok;
}

static uint64_t read_io(void *opaque,hwaddr offset,unsigned size)
{
    CHECK(current_cpu&&current_cpu->running&&offset==0&&size==4);
    ++reads;
    if(phase==0) {
        /* Invoke the retained skip path from an actual guest MMIO access.
         * This deliberately controls the skip, not its automatic discovery.
         */
        icount_cpu_skip(current_cpu,5);
    }
    return 7;
}
static void write_io(void *opaque,hwaddr offset,uint64_t value,unsigned size)
{
    CHECK(false);
}
static const MemoryRegionOps ops={
    .read=read_io,.write=write_io,.endianness=DEVICE_LITTLE_ENDIAN,
    .valid={.min_access_size=4,.max_access_size=4},
    .impl={.min_access_size=4,.max_access_size=4},
};
int __wrap_tcg_cpu_exec(CPUState *cpu)
{
    if(done)return EXCP_INTERRUPT;
    CHECK(++calls<1000);
    CPUARMState *env=&ARM_CPU(cpu)->env;
    if(!ready) {
        env->regs[15]=phase==2 ? BASE+0x20 : BASE;
        env->regs[1]=0x60000000;ready=true;
    }
    LqTcgPreparedResult result={11,22,-33,44};
    CHECK(!lq_tcg_run_prepared(NULL,1,__real_tcg_cpu_exec,&result));
    CHECK(result.granted==11&&result.slots==22&&result.exception==-33&&result.instructions==44);
    CHECK(lq_tcg_run_prepared(cpu,phase==2 ? 16 : 8-slots,__real_tcg_cpu_exec,&result));
    slots+=result.slots;instructions+=result.instructions;
    CHECK(instructions<=slots);
    if(phase<2&&slots==8) {
        CHECK(instructions==(phase==0 ? 3 : 8));
        CHECK(env->regs[0]==8&&env->regs[15]==BASE+4&&reads==phase+1);
        printf("TCG accounting row: phase=%u cycles=%" PRIu64 " instructions=%" PRIu64 " r0=%u pc=%u\n",phase,slots,instructions,env->regs[0],env->regs[15]);
        ++phase;slots=instructions=0;ready=false;
    } else if(phase==2&&result.exception==EXCP_HLT) {
        CHECK(slots==1&&instructions==1&&cpu->halted&&env->regs[15]==BASE+0x22);
        CHECK(lq_tcg_run_prepared(cpu,4,__real_tcg_cpu_exec,&result));
        CHECK(!result.slots&&!result.instructions&&result.exception==EXCP_HALTED);
        CHECK(lq_tcg_run_prepared(cpu,0,__real_tcg_cpu_exec,&result));
        CHECK(!result.granted&&!result.slots&&!result.instructions&&cpu->halted);
        done=true;bql_lock();qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);bql_unlock();
    }
    fflush(stdout);return result.exception;
}
int qemu_default_main(void)
{
    int status=qemu_main_loop();
    CHECK((uint64_t)icount_get_raw()-raw_baseline==12);
    puts("TCG accounting native total: instructions=12");
    qemu_cleanup(status);CHECK(done);
    printf("TCG accounting: checks=%u cycles=17 instructions=12 skip=5 wfi=1 halted=1 zero=1\n",checks);return status;
}
int(*qemu_main)(void)=qemu_default_main;
int main(int argc,char **argv)
{
    qemu_init(argc,argv);CHECK(first_cpu&&!CPU_NEXT(first_cpu));
    const char *mode=getenv("LQEMU_TCG_ACCOUNTING_CONTROL");
    control=mode&&!strcmp(mode,"count-skips") ? 1 : mode&&!strcmp(mode,"drop-count") ? 2 : 0;
    static const uint8_t code[]={8,0x68,1,0x30,0xfe,0xe7},wfi[]={0x30,0xbf};
    CHECK(address_space_write(&address_space_memory,BASE,MEMTXATTRS_UNSPECIFIED,code,sizeof(code))==MEMTX_OK);
    CHECK(address_space_write(&address_space_memory,BASE+0x20,MEMTXATTRS_UNSPECIFIED,wfi,sizeof(wfi))==MEMTX_OK);
    memory_region_init_io(&mmio,NULL,&ops,NULL,"tcg-accounting",4096);
    memory_region_add_subregion(get_system_memory(),0x60000000,&mmio);
    ARM_CPU(first_cpu)->env.thumb=1;raw_baseline=(uint64_t)icount_get_raw();
    vm_start();return qemu_default_main();
}
