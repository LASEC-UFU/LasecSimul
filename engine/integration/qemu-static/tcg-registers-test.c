/* Real GDB registry access and register-driven Thumb/VFP execution.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu-main.h"
#include "target/arm/cpu.h"
#include "exec/address-spaces.h"
#include "exec/cpu-common.h"
#include "exec/gdbstub.h"
#include "qemu/main-loop.h"
#include "sysemu/runstate.h"
#include "sysemu/sysemu.h"
#include "prepared_run.h"
#include "registers.h"

#define BASE 0x20001000u
static unsigned checks, phase, calls, d0_reg, fpscr_reg, msp_reg;
static bool tested, fp_ready, done;
static unsigned wide_reg, wide_writes;
static int control;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "TCG registers check %d: %s\n", __LINE__, #x); abort(); } ++checks; } while (0)
int __real_tcg_cpu_exec(CPUState *cpu);
int __wrap_tcg_cpu_exec(CPUState *cpu);
int __real_lq_tcg_gdb_get_le(CPUState *,unsigned,uint64_t *,unsigned *);
int __wrap_lq_tcg_gdb_get_le(CPUState *,unsigned,uint64_t *,unsigned *);
int __real_lq_tcg_gdb_set_le(CPUState *,unsigned,uint64_t);
int __wrap_lq_tcg_gdb_set_le(CPUState *,unsigned,uint64_t);

int __wrap_lq_tcg_gdb_get_le(CPUState *cpu,unsigned reg,uint64_t *value,unsigned *bits)
{
    int status=__real_lq_tcg_gdb_get_le(cpu,reg,value,bits);
    if(!status&&control==2&&*bits==64) {
        *value=(uint32_t)*value;
        puts("TCG register fault: 64-bit read truncated");fflush(stdout);
    }
    return status;
}
int __wrap_lq_tcg_gdb_set_le(CPUState *cpu,unsigned reg,uint64_t value)
{
    if(cpu&&current_cpu==cpu&&qemu_cpu_is_self(cpu)&&bql_locked()&&!qatomic_read(&cpu->running)) {
        if((control==1&&reg==0)||(control==3&&msp_reg&&reg==msp_reg)) {
            puts(control==1 ? "TCG register fault: core write ignored" : "TCG register fault: unsupported write reported as success");fflush(stdout);
            return 0;
        }
    }
    return __real_lq_tcg_gdb_set_le(cpu,reg,value);
}
static int wide_get(CPUState *cpu,GByteArray *bytes,int reg)
{
    static const uint8_t value[16]={1,2,3,4};
    g_byte_array_append(bytes,value,sizeof(value));return sizeof(value);
}
static int wide_set(CPUState *cpu,uint8_t *bytes,int reg)
{
    ++wide_writes;return 16;
}
static const char *const wide_names[]={"test-wide"};
static const GDBFeature wide_feature={.xmlname="lqemu-test-wide.xml",.xml="",.name="org.lqemu.test.wide",.regs=wide_names,.num_regs=1};

static unsigned number(CPUState *cpu, const char *name)
{
    GArray *list = gdb_get_register_list(cpu);
    unsigned found = UINT_MAX, matches = 0;
    for (unsigned i=0; i<list->len; ++i) {
        GDBRegDesc *item=&g_array_index(list,GDBRegDesc,i);
        if (item->name && !strcmp(item->name,name)) {found=item->gdb_reg; ++matches;}
    }
    g_array_unref(list);
    CHECK(matches == 1);
    return found;
}
static uint64_t get(CPUState *cpu, unsigned reg, unsigned width)
{
    uint64_t value=0xdeadbeefbadc0ffe;unsigned bits=99;
    CHECK(lq_tcg_gdb_get_le(cpu,reg,&value,&bits)==0 && bits==width);
    return value;
}
static void initial(CPUState *cpu)
{
    for (unsigned reg=0;reg<16;++reg) {
        uint32_t value=0x12345600u+reg;
        CHECK(lq_tcg_gdb_set_le(cpu,reg,value)==0);
        CHECK(get(cpu,reg,32)==(reg==13 ? value&~3u : reg==15 ? value&~1u : value));
    }
    CHECK(lq_tcg_gdb_set_le(cpu,13,0x2001ffef)==0 && get(cpu,13,32)==0x2001ffec);
    CHECK(lq_tcg_gdb_set_le(cpu,15,BASE|1)==0 && get(cpu,15,32)==BASE);
    unsigned xpsr=number(cpu,"xpsr");CHECK(xpsr==25);
    uint64_t original=get(cpu,xpsr,32);
    CHECK(lq_tcg_gdb_set_le(cpu,xpsr,(original^(1u<<31))|0x1ff)==0);
    uint64_t modified=get(cpu,xpsr,32);
    CHECK((modified&0x1ff)==(original&0x1ff) && ((modified^original)&(1u<<31)));
    CHECK(lq_tcg_gdb_set_le(cpu,xpsr,original)==0);
    for(unsigned i=0;i<16;++i) {
        char name[8];snprintf(name,sizeof(name),"d%u",i);
        unsigned reg=number(cpu,name);if(!i)d0_reg=reg;
        uint64_t value=UINT64_C(0xfedcba9876543210)^((uint64_t)i<<48)^i;
        CHECK(lq_tcg_gdb_set_le(cpu,reg,value)==0);
        CHECK(get(cpu,reg,64)==value);
    }
    fpscr_reg=number(cpu,"fpscr");
    CHECK(lq_tcg_gdb_set_le(cpu,fpscr_reg,0)==0 && get(cpu,fpscr_reg,32)==0);
    CHECK(lq_tcg_gdb_set_le(cpu,fpscr_reg,1u<<22)==0 && get(cpu,fpscr_reg,32)==(1u<<22));
    CHECK(lq_tcg_gdb_set_le(cpu,fpscr_reg,0)==0);
    const char *system[]={"msp","psp","primask","basepri","faultmask","control"};
    for(unsigned i=0;i<ARRAY_SIZE(system);++i) {
        unsigned reg=number(cpu,system[i]);get(cpu,reg,32);
        if(!i)msp_reg=reg;
    }
    uint64_t before=get(cpu,msp_reg,32);
    CHECK(lq_tcg_gdb_set_le(cpu,msp_reg,before)==-ENOTSUP);
    CHECK(get(cpu,msp_reg,32)==before);
    uint64_t untouched=UINT64_C(0xfeedfacebadc0ffe);unsigned width=77;
    CHECK(lq_tcg_gdb_get_le(cpu,UINT_MAX,&untouched,&width)==-ENOENT);
    CHECK(untouched==UINT64_C(0xfeedfacebadc0ffe) && width==77);
    CHECK(lq_tcg_gdb_get_le(cpu,20,&untouched,&width)==-ENOENT);
    CHECK(untouched==UINT64_C(0xfeedfacebadc0ffe) && width==77);
    CHECK(lq_tcg_gdb_set_le(cpu,UINT_MAX,0)==-ENOENT);
    CHECK(lq_tcg_gdb_set_le(cpu,20,0)==-ENOENT);
    before=get(cpu,0,32);
    CHECK(lq_tcg_gdb_set_le(cpu,0,UINT64_C(1)<<32)==-ERANGE && get(cpu,0,32)==before);
    CHECK(lq_tcg_gdb_get_le(cpu,0,NULL,&width)==-EINVAL);
    CHECK(lq_tcg_gdb_get_le(cpu,0,&untouched,NULL)==-EINVAL);
    CHECK(lq_tcg_gdb_get_le(cpu,wide_reg,&untouched,&width)==-ENOTSUP);
    CHECK(untouched==UINT64_C(0xfeedfacebadc0ffe) && width==77);
    CHECK(lq_tcg_gdb_set_le(cpu,wide_reg,0)==-ENOTSUP && wide_writes==0);
    CHECK(lq_tcg_gdb_set_le(cpu,13,0x2001fff0)==0);
    CHECK(lq_tcg_gdb_set_le(cpu,0,9)==0);
    CHECK(lq_tcg_gdb_set_le(cpu,15,BASE)==0);
    printf("TCG register map: d0=%u fpscr=%u msp=%u core=16 fp=16 system=6\n",d0_reg,fpscr_reg,msp_reg);
}
int __wrap_tcg_cpu_exec(CPUState *cpu)
{
    if(done)return EXCP_INTERRUPT;
    CHECK(++calls<1000);
    bql_lock();
    if(!tested){initial(cpu);tested=true;}
    if(phase==1&&!fp_ready) {
        CHECK(lq_tcg_gdb_set_le(cpu,d0_reg,UINT64_C(0x400000003f800000))==0);
        CHECK(lq_tcg_gdb_set_le(cpu,15,BASE+0x20)==0);fp_ready=true;
    }
    bql_unlock();
    uint64_t unchanged=55;unsigned bits=77;
    CHECK(lq_tcg_gdb_get_le(cpu,0,&unchanged,&bits)==-EINVAL && unchanged==55 && bits==77);
    LqTcgPreparedResult result;
    CHECK(lq_tcg_run_prepared(cpu,2,__real_tcg_cpu_exec,&result));
    if(result.slots!=2)return result.exception;
    bql_lock();
    CHECK(get(cpu,0,32)==(phase ? 0x3f800000 : 10));
    CHECK(get(cpu,15,32)==BASE+(phase ? 0x24 : 2));
    bql_unlock();
    printf("TCG register execution: phase=%u r0=%u\n",phase,ARM_CPU(cpu)->env.regs[0]);
    if(++phase==2){done=true;qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);}
    fflush(stdout);return result.exception;
}
int qemu_default_main(void)
{
    int status=qemu_main_loop();qemu_cleanup(status);CHECK(done);
    printf("TCG registers: checks=%u core=16 dregs=16 system=6 unsupported_write=1 integer_r0=10 fp_r0=1065353216\n",checks);
    return status;
}
int(*qemu_main)(void)=qemu_default_main;
int main(int argc,char **argv)
{
    qemu_init(argc,argv);CHECK(first_cpu&&!CPU_NEXT(first_cpu));
    const char *mode=getenv("LQEMU_TCG_REGISTER_CONTROL");
    control=mode&&!strcmp(mode,"drop-write") ? 1 : mode&&!strcmp(mode,"truncate64") ? 2 : mode&&!strcmp(mode,"pretend-system-write") ? 3 : 0;
    wide_reg=first_cpu->gdb_num_regs;
    gdb_register_coprocessor(first_cpu,wide_get,wide_set,&wide_feature,0);
    uint64_t value=1;unsigned bits=2;
    CHECK(lq_tcg_gdb_get_le(first_cpu,0,&value,&bits)==-EINVAL && value==1 && bits==2);
    CHECK(lq_tcg_gdb_set_le(first_cpu,0,9)==-EINVAL);
    static const uint8_t core[]={0x01,0x30,0xfe,0xe7};
    /* Assembled for Cortex-M4/FPv4-SP-D16: vmov r0,s0; b . */
    static const uint8_t fp[]={0x10,0xee,0x10,0x0a,0xfe,0xe7};
    CHECK(address_space_write(&address_space_memory,BASE,MEMTXATTRS_UNSPECIFIED,core,sizeof(core))==MEMTX_OK);
    CHECK(address_space_write(&address_space_memory,BASE+0x20,MEMTXATTRS_UNSPECIFIED,fp,sizeof(fp))==MEMTX_OK);
    uint8_t cpacr[]={0x00,0x00,0xf0,0x00};
    CHECK(address_space_write(cpu_get_address_space(first_cpu,0),0xe000ed88,MEMTXATTRS_UNSPECIFIED,cpacr,sizeof(cpacr))==MEMTX_OK);
    ARM_CPU(first_cpu)->env.thumb=1;
    vm_start();return qemu_default_main();
}
