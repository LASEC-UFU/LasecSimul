/* Real TCG debugger stop/remove/resume. SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu-main.h"
#include "target/arm/cpu.h"
#include "exec/address-spaces.h"
#include "exec/breakpoint.h"
#include "qemu/main-loop.h"
#include "sysemu/runstate.h"
#include "sysemu/sysemu.h"
#include "prepared_run.h"
#include "debug_points.h"

#define BASE 0x20001000u
#define DATA 0x20002000u
static unsigned checks,calls,phase;
static bool initialized,done;
static unsigned control;
static uint64_t slots;
#define CHECK(x) do { if(!(x)){fprintf(stderr,"TCG points check %d: %s\n",__LINE__,#x);abort();}++checks;}while(0)
int __real_tcg_cpu_exec(CPUState *);
int __wrap_tcg_cpu_exec(CPUState *);
int __real_lq_tcg_breakpoint(CPUState *,uint32_t,bool);
int __wrap_lq_tcg_breakpoint(CPUState *,uint32_t,bool);
int __real_lq_tcg_watchpoint(CPUState *,uint32_t,uint32_t,unsigned,bool);
int __wrap_lq_tcg_watchpoint(CPUState *,uint32_t,uint32_t,unsigned,bool);

int __wrap_lq_tcg_breakpoint(CPUState *cpu,uint32_t address,bool on)
{
    if(control==1&&on&&cpu&&current_cpu==cpu&&bql_locked()) {
        puts("TCG points fault: breakpoint insertion discarded");fflush(stdout);return 0;
    }
    return __real_lq_tcg_breakpoint(cpu,address,on);
}
int __wrap_lq_tcg_watchpoint(CPUState *cpu,uint32_t address,uint32_t size,unsigned access,bool on)
{
    if(on&&address==DATA&&size==4&&cpu&&current_cpu==cpu&&bql_locked()&&
       ((control==2&&access==2)||(control==3&&access==1))) {
        puts("TCG points fault: watchpoint insertion discarded");fflush(stdout);return 0;
    }
    return __real_lq_tcg_watchpoint(cpu,address,size,access,on);
}

static uint32_t data(void)
{
    uint8_t bytes[4];
    CHECK(address_space_read(&address_space_memory,DATA,MEMTXATTRS_UNSPECIFIED,bytes,4)==MEMTX_OK);
    return ldl_le_p(bytes);
}
static void initial(CPUState *cpu)
{
    CHECK(lq_tcg_breakpoint(NULL,BASE,true)==-EINVAL);
    CHECK(lq_tcg_watchpoint(cpu,DATA,0,1,true)==-EINVAL);
    CHECK(lq_tcg_watchpoint(cpu,UINT32_MAX,2,1,true)==-EINVAL);
    CHECK(lq_tcg_watchpoint(cpu,DATA,4,0,true)==-EINVAL);
    CHECK(lq_tcg_watchpoint(cpu,DATA,4,4,true)==-EINVAL);
    CHECK(lq_tcg_watchpoint(cpu,DATA,4,8,true)==-EINVAL);
    CHECK(QTAILQ_EMPTY(&cpu->breakpoints)&&QTAILQ_EMPTY(&cpu->watchpoints));
    CHECK(lq_tcg_breakpoint(cpu,BASE,false)==-ENOENT);
    CHECK(lq_tcg_watchpoint(cpu,DATA,4,3,false)==-ENOENT);
    CHECK(lq_tcg_watchpoint(cpu,UINT32_MAX,1,3,true)==0);
    CHECK(lq_tcg_watchpoint(cpu,UINT32_MAX,1,3,false)==0);
    CHECK(lq_tcg_watchpoint(cpu,DATA-1,4098,3,true)==0);
    CHECK(lq_tcg_watchpoint(cpu,DATA-1,4098,1,false)==-ENOENT);
    CHECK(lq_tcg_watchpoint(cpu,DATA-1,4098,3,false)==0);
    CHECK(lq_tcg_breakpoint(cpu,BASE,true)==0);
    CHECK(lq_tcg_breakpoint(cpu,BASE,true)==0);
    CHECK(QTAILQ_FIRST(&cpu->breakpoints)&&!QTAILQ_NEXT(QTAILQ_FIRST(&cpu->breakpoints),entry));
    CPUARMState *env=&ARM_CPU(cpu)->env;
    env->regs[15]=BASE;env->regs[0]=0;env->regs[1]=DATA;env->regs[2]=0;
}
int __wrap_tcg_cpu_exec(CPUState *cpu)
{
    if(done)return EXCP_INTERRUPT;
    CHECK(++calls<1000);
    bql_lock();
    if(!initialized){initial(cpu);initialized=true;}
    bql_unlock();
    CHECK(lq_tcg_breakpoint(cpu,BASE,true)==-EINVAL);
    CHECK(lq_tcg_watchpoint(cpu,DATA,4,3,true)==-EINVAL);
    LqTcgPreparedResult result;
    CHECK(lq_tcg_run_prepared(cpu,8-slots,__real_tcg_cpu_exec,&result));
    slots+=result.slots;CHECK(slots<=8);
    bql_lock();
    CPUARMState *env=&ARM_CPU(cpu)->env;
    if(result.exception==EXCP_DEBUG) {
        if(phase==0) {
            CHECK(env->regs[15]==BASE&&env->regs[0]==0&&data()==0);
            CHECK(!cpu->watchpoint_hit);
            CHECK(lq_tcg_breakpoint(cpu,BASE,false)==0);
            CHECK(lq_tcg_breakpoint(cpu,BASE,false)==-ENOENT);
            CHECK(QTAILQ_EMPTY(&cpu->breakpoints));
            CHECK(lq_tcg_watchpoint(cpu,DATA,4,2,true)==0);
            CHECK(lq_tcg_watchpoint(cpu,DATA,4,2,true)==0);
            CHECK(QTAILQ_FIRST(&cpu->watchpoints)&&!QTAILQ_NEXT(QTAILQ_FIRST(&cpu->watchpoints),entry));
        } else if(phase==1) {
            CHECK(env->regs[15]==BASE+2&&env->regs[0]==7&&data()==0);
            CHECK(cpu->watchpoint_hit&&(cpu->watchpoint_hit->flags&BP_WATCHPOINT_HIT_WRITE));
            CHECK(cpu->watchpoint_hit->hitaddr==DATA);
            CHECK(lq_tcg_watchpoint(cpu,DATA,4,2,false)==0);
            CHECK(!cpu->watchpoint_hit&&QTAILQ_EMPTY(&cpu->watchpoints));
            CHECK(lq_tcg_watchpoint(cpu,DATA,4,1,true)==0);
        } else {
            CHECK(phase==2&&env->regs[15]==BASE+4&&env->regs[2]==0&&data()==7);
            CHECK(cpu->watchpoint_hit&&(cpu->watchpoint_hit->flags&BP_WATCHPOINT_HIT_READ));
            CHECK(lq_tcg_watchpoint(cpu,DATA,4,1,false)==0);
            CHECK(!cpu->watchpoint_hit&&QTAILQ_EMPTY(&cpu->watchpoints));
        }
        printf("TCG points stop: phase=%u pc=%u r0=%u r2=%u data=%u\n",phase,env->regs[15],env->regs[0],env->regs[2],data());
        ++phase;
        bql_unlock();fflush(stdout);return EXCP_INTERRUPT;
    }
    if(slots==8) {
        CHECK(phase==3&&env->regs[15]==BASE+6&&env->regs[0]==7&&env->regs[2]==7&&data()==7);
        CHECK(QTAILQ_EMPTY(&cpu->watchpoints)&&QTAILQ_EMPTY(&cpu->breakpoints));
        done=true;qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);
    }
    bql_unlock();return result.exception;
}
int qemu_default_main(void)
{
    int status=qemu_main_loop();qemu_cleanup(status);CHECK(done);
    printf("TCG points: checks=%u stops=3 breakpoint=1 write=1 read=1 resumed=1\n",checks);return status;
}
int(*qemu_main)(void)=qemu_default_main;
int main(int argc,char **argv)
{
    qemu_init(argc,argv);CHECK(first_cpu&&!CPU_NEXT(first_cpu));
    const char *mode=getenv("LQEMU_TCG_POINTS_CONTROL");
    control=mode&&!strcmp(mode,"drop-breakpoint") ? 1 : mode&&!strcmp(mode,"drop-write") ? 2 : mode&&!strcmp(mode,"drop-read") ? 3 : 0;
    CHECK(lq_tcg_breakpoint(first_cpu,BASE,true)==-EINVAL);
    /* movs r0,#7; str r0,[r1]; ldr r2,[r1]; b . */
    static const uint8_t code[]={7,0x20,8,0x60,0x0a,0x68,0xfe,0xe7};
    CHECK(address_space_write(&address_space_memory,BASE,MEMTXATTRS_UNSPECIFIED,code,sizeof(code))==MEMTX_OK);
    ARM_CPU(first_cpu)->env.thumb=1;
    vm_start();return qemu_default_main();
}
