/* Real v7-M stack banking, privilege transition and masked IRQ dispatch.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu-main.h"
#include "target/arm/cpu.h"
#include "exec/address-spaces.h"
#include "exec/cpu-common.h"
#include "exec/breakpoint.h"
#include "exec/gdbstub.h"
#include "qemu/main-loop.h"
#include "sysemu/runstate.h"
#include "sysemu/sysemu.h"
#include "prepared_run.h"
#include "registers.h"
#include "arm_irq.h"
#include "arm_system.h"

#define BASE 0x20001000u
#define LOOP (BASE+0x40)
#define HANDLER (BASE+0x80)
#define MSP 0x2001f000u
#define PSP 0x2001e000u
static unsigned checks,calls,phase,sysreg[6];
static uint64_t phase_slots;
static bool initialized,ready,handler_checked,done,in_system_write;
static int control;
static const char *const names[]={"msp","psp","primask","basepri","faultmask","control"};
#define CHECK(x) do { if(!(x)){fprintf(stderr,"TCG M-system check %d: %s\n",__LINE__,#x);abort();}++checks;}while(0)
int __real_tcg_cpu_exec(CPUState *);
int __wrap_tcg_cpu_exec(CPUState *);
int __real_lq_tcg_arm_system_write(CPUState *,unsigned,uint32_t);
int __wrap_lq_tcg_arm_system_write(CPUState *,unsigned,uint32_t);
void __real_arm_rebuild_hflags(CPUARMState *);
void __wrap_arm_rebuild_hflags(CPUARMState *);

int __wrap_lq_tcg_arm_system_write(CPUState *cpu,unsigned reg,uint32_t value)
{
    bool previous=in_system_write;in_system_write=true;
    CPUARMState *env=&ARM_CPU(cpu)->env;
    uint32_t sp=env->regs[13],other=env->v7m.other_sp;
    int result=__real_lq_tcg_arm_system_write(cpu,reg,value);
    if(!result&&control==2&&reg==LQ_ARM_CONTROL) {
        env->regs[13]=sp;env->v7m.other_sp=other;
        puts("TCG M-system fault: stack bank switch discarded");fflush(stdout);
    }
    if(!result&&control==3&&reg==LQ_ARM_PRIMASK) {
        env->v7m.primask[M_REG_NS]=value;
        puts("TCG M-system fault: PRIMASK width mask discarded");fflush(stdout);
    }
    in_system_write=previous;return result;
}
void __wrap_arm_rebuild_hflags(CPUARMState *env)
{
    if(control==1&&in_system_write) {
        puts("TCG M-system fault: hflags rebuild omitted");fflush(stdout);return;
    }
    __real_arm_rebuild_hflags(env);
}
static uint32_t get(CPUState *cpu,unsigned reg)
{
    uint64_t value=0;unsigned bits=0;
    CHECK(lq_tcg_gdb_get_le(cpu,reg,&value,&bits)==0&&bits==32);return value;
}
static void set(CPUState *cpu,unsigned reg,uint32_t value)
{
    int result=lq_tcg_gdb_set_le(cpu,reg,value);
    if(result) {printf("TCG M-system write refused: reg=%u status=%d\n",reg,result);fflush(stdout);}
    CHECK(result==0);
}
static uint32_t pending(CPUState *cpu)
{
    uint8_t bytes[4];
    CHECK(address_space_read(cpu_get_address_space(cpu,0),0xe000e200,MEMTXATTRS_UNSPECIFIED,bytes,4)==MEMTX_OK);
    return ldl_le_p(bytes);
}
static void initial(CPUState *cpu)
{
    GArray *list=gdb_get_register_list(cpu);
    for(unsigned n=0;n<6;++n) {
        unsigned found=0;
        for(unsigned i=0;i<list->len;++i) {
            GDBRegDesc *d=&g_array_index(list,GDBRegDesc,i);
            if(d->name&&!strcmp(d->name,names[n])){sysreg[n]=d->gdb_reg;++found;}
        }
        CHECK(found==1);
    }
    g_array_unref(list);
    set(cpu,sysreg[0],MSP|3);set(cpu,sysreg[1],PSP|3);
    CHECK(get(cpu,sysreg[0])==MSP&&get(cpu,sysreg[1])==PSP&&get(cpu,13)==MSP);
    for(unsigned i=2;i<5;++i) {
        set(cpu,sysreg[i],UINT32_MAX);
        CHECK(get(cpu,sysreg[i])==(i==3 ? 255 : 1));
        set(cpu,sysreg[i],0);
    }
    set(cpu,sysreg[5],UINT32_MAX);
    CHECK(get(cpu,sysreg[5])==7&&get(cpu,13)==PSP);
    CHECK(get(cpu,sysreg[0])==MSP&&get(cpu,sysreg[1])==PSP);
    set(cpu,sysreg[0],MSP-0x1001);set(cpu,sysreg[1],PSP-0x1001);
    CHECK(get(cpu,13)==((PSP-0x1001)&~3u));
    set(cpu,sysreg[5],0);
    CHECK(get(cpu,13)==((MSP-0x1001)&~3u));
    set(cpu,sysreg[0],MSP);set(cpu,sysreg[1],PSP);
    uint32_t before=get(cpu,sysreg[5]);
    CHECK(lq_tcg_arm_system_write(cpu,255,0)==-ENOENT);
    CHECK(get(cpu,sysreg[5])==before);
    puts("TCG M-system banks: masks and MSP/PSP preservation passed");
}
static void setup(CPUState *cpu)
{
    if(phase<2) {
        set(cpu,sysreg[2],1);set(cpu,sysreg[5],phase ? 0 : 1);
        set(cpu,15,BASE);
    } else if(phase==2) {
        set(cpu,sysreg[5],2);set(cpu,sysreg[2],1);set(cpu,15,LOOP);set(cpu,7,0);
        CHECK(cpu_breakpoint_insert(cpu,HANDLER,BP_GDB,NULL)==0);
        CHECK(lq_tcg_arm_set_irq(cpu,0,true)&&lq_tcg_arm_set_irq(cpu,0,false));
    } else if(phase==3) set(cpu,sysreg[2],0);
    else if(phase==4) {
        set(cpu,sysreg[3],0x80);
        CHECK(lq_tcg_arm_set_irq(cpu,0,true)&&lq_tcg_arm_set_irq(cpu,0,false));
    } else if(phase==5) set(cpu,sysreg[3],0);
    else if(phase==6) {
        set(cpu,sysreg[4],1);
        CHECK(lq_tcg_arm_set_irq(cpu,0,true)&&lq_tcg_arm_set_irq(cpu,0,false));
    } else set(cpu,sysreg[4],0);
}
int __wrap_tcg_cpu_exec(CPUState *cpu)
{
    if(done)return EXCP_INTERRUPT;
    CHECK(++calls<1000);
    bql_lock();
    if(!initialized){initial(cpu);initialized=true;}
    if(!ready){setup(cpu);ready=true;}
    bql_unlock();
    CHECK(lq_tcg_arm_system_write(cpu,LQ_ARM_PRIMASK,0)==-EINVAL);
    uint64_t budget=phase<2 ? 3 : 16;
    LqTcgPreparedResult result;
    CHECK(lq_tcg_run_prepared(cpu,budget-phase_slots,__real_tcg_cpu_exec,&result));
    phase_slots+=result.slots;CHECK(phase_slots<=budget);
    bql_lock();
    if(result.exception==EXCP_DEBUG) {
        CHECK(phase==3&&!handler_checked);
        CHECK(get(cpu,25)%512==16&&get(cpu,15)==HANDLER);
        CHECK(get(cpu,13)==MSP&&get(cpu,sysreg[1])==PSP-32);
        set(cpu,sysreg[5],2);
        CHECK(!(get(cpu,sysreg[5])&2)&&get(cpu,13)==MSP&&get(cpu,sysreg[1])==PSP-32);
        CHECK(cpu_breakpoint_remove(cpu,HANDLER,BP_GDB)==0);
        handler_checked=true;puts("TCG M-system handler: SPSEL ignored; stacked PSP and active MSP preserved");
        bql_unlock();return EXCP_INTERRUPT;
    }
    if(phase_slots==budget) {
        if(phase<2) {
            CHECK(get(cpu,0)==0&&get(cpu,sysreg[2])==(phase ? 0 : 1));
            printf("TCG M-system privilege: phase=%u primask=%u\n",phase,get(cpu,sysreg[2]));
        } else {
            unsigned expected=(phase-1)/2;
            CHECK(get(cpu,7)==expected&&get(cpu,25)%512==0&&get(cpu,15)==LOOP);
            CHECK(get(cpu,sysreg[0])==MSP&&get(cpu,sysreg[1])==PSP&&get(cpu,13)==PSP);
            CHECK((pending(cpu)&1)==(phase%2 ? 0 : 1));
            printf("TCG M-system IRQ: phase=%u handlers=%u pending=%u\n",phase,get(cpu,7),pending(cpu)&1);
        }
        phase_slots=0;ready=false;
        if(++phase==8){CHECK(handler_checked);done=true;qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);}
    }
    bql_unlock();fflush(stdout);return result.exception;
}
static void write32(CPUState *cpu,hwaddr address,uint32_t value)
{
    uint8_t bytes[4];stl_le_p(bytes,value);
    CHECK(address_space_write(cpu_get_address_space(cpu,0),address,MEMTXATTRS_UNSPECIFIED,bytes,4)==MEMTX_OK);
}
int qemu_default_main(void)
{
    int status=qemu_main_loop();qemu_cleanup(status);CHECK(done);
    printf("TCG M-system: checks=%u phases=8 handler_control=1 privilege=1 stack_banks=1 irq_masks=3\n",checks);
    return status;
}
int(*qemu_main)(void)=qemu_default_main;
int main(int argc,char **argv)
{
    qemu_init(argc,argv);CHECK(first_cpu&&!CPU_NEXT(first_cpu));
    const char *mode=getenv("LQEMU_TCG_SYSTEM_CONTROL");
    control=mode&&!strcmp(mode,"no-hflags") ? 1 : mode&&!strcmp(mode,"no-stack") ? 2 : mode&&!strcmp(mode,"no-mask") ? 3 : 0;
    CHECK(lq_tcg_arm_system_write(first_cpu,LQ_ARM_PRIMASK,0)==-EINVAL);
    /* cpsie i; mrs r0,primask; b . (assembled for Cortex-M4) */
    static const uint8_t code[]={0x62,0xb6,0xef,0xf3,0x10,0x80,0xfe,0xe7};
    static const uint8_t loop[]={0xfe,0xe7},handler[]={0x01,0x37,0x70,0x47};
    CHECK(address_space_write(&address_space_memory,BASE,MEMTXATTRS_UNSPECIFIED,code,sizeof(code))==MEMTX_OK);
    CHECK(address_space_write(&address_space_memory,LOOP,MEMTXATTRS_UNSPECIFIED,loop,sizeof(loop))==MEMTX_OK);
    CHECK(address_space_write(&address_space_memory,HANDLER,MEMTXATTRS_UNSPECIFIED,handler,sizeof(handler))==MEMTX_OK);
    write32(first_cpu,0x20000040,HANDLER|1);write32(first_cpu,0xe000ed08,0x20000000);write32(first_cpu,0xe000e100,1);
    uint8_t priority=0x80;
    CHECK(address_space_write(cpu_get_address_space(first_cpu,0),0xe000e400,MEMTXATTRS_UNSPECIFIED,&priority,1)==MEMTX_OK);
    ARM_CPU(first_cpu)->env.thumb=1;
    vm_start();return qemu_default_main();
}
