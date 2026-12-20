/* Borrowed backing updates and physical TB invalidation across aliases.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu-main.h"
#include "target/arm/cpu.h"
#include "exec/address-spaces.h"
#include "exec/exec-all.h"
#include "qapi/error.h"
#include "qemu/main-loop.h"
#include "sysemu/runstate.h"
#include "sysemu/sysemu.h"
#include "prepared_run.h"
#include "debug_memory.h"

#define RAM 0x60000000u
#define ROM (RAM+0x4000)
#define ALIAS 0x61000000u
static MemoryRegion a,b,io,rom,alias;
static unsigned checks,calls,phase,invalidations,callbacks,control;
static uint64_t delivered,starts[8],ends[8];
static bool initialized,ready,done,in_adapter;
static uint32_t requested;
#define CHECK(x) do { if(!(x)){fprintf(stderr,"TCG invalidate check %d: %s\n",__LINE__,#x);abort();}++checks;}while(0)
int __real_tcg_cpu_exec(CPUState *);
int __wrap_tcg_cpu_exec(CPUState *);
int __real_lq_tcg_arm_invalidate(CPUState *,uint32_t,size_t);
int __wrap_lq_tcg_arm_invalidate(CPUState *,uint32_t,size_t);
void __real_tb_invalidate_phys_range(tb_page_addr_t,tb_page_addr_t);
void __wrap_tb_invalidate_phys_range(tb_page_addr_t,tb_page_addr_t);

int __wrap_lq_tcg_arm_invalidate(CPUState *cpu,uint32_t address,size_t length)
{
    if(control==1&&phase==2&&address==RAM&&length==2&&bql_locked()) {
        puts("TCG invalidate fault: invalidation discarded");fflush(stdout);return 0;
    }
    bool before=in_adapter;in_adapter=true;requested=address;
    int status=__real_lq_tcg_arm_invalidate(cpu,address,length);in_adapter=before;return status;
}
void __wrap_tb_invalidate_phys_range(tb_page_addr_t start,tb_page_addr_t last)
{
    if(in_adapter) {
        CHECK(invalidations<8);starts[invalidations]=start;ends[invalidations++]=last;
        if(control==2) {
            last=requested+(last-start);start=requested;
            puts("TCG invalidate fault: guest address used as RAM offset");fflush(stdout);
        }
    }
    __real_tb_invalidate_phys_range(start,last);
}
static uint64_t read_io(void *o,hwaddr a,unsigned s){++callbacks;return 0;}
static void write_io(void *o,hwaddr a,uint64_t v,unsigned s){++callbacks;}
static const MemoryRegionOps ops={.read=read_io,.write=write_io,.endianness=DEVICE_LITTLE_ENDIAN};
static void initial(CPUState *cpu)
{
    CHECK(lq_tcg_arm_invalidate(NULL,RAM,2)==-EINVAL);
    CHECK(lq_tcg_arm_invalidate(cpu,UINT32_MAX,2)==-EINVAL);
    CHECK(lq_tcg_arm_invalidate(cpu,RAM+0x1ff0,32)==-ENXIO);
    CHECK(lq_tcg_arm_invalidate(cpu,RAM+0x1ff0,0x2020)==-ENXIO);
    CHECK(lq_tcg_arm_invalidate(cpu,0xe000e200,4)==-ENXIO);
    CHECK(lq_tcg_arm_invalidate(cpu,RAM,0)==0&&!invalidations&&!callbacks);
    CHECK(lq_tcg_arm_invalidate(cpu,RAM+0xff0,32)==0&&invalidations==2);
    CHECK(starts[0]==memory_region_get_ram_addr(&a)+0xff0&&ends[0]==starts[0]+15);
    CHECK(starts[1]==memory_region_get_ram_addr(&b)&&ends[1]==starts[1]+15);
}
int __wrap_tcg_cpu_exec(CPUState *cpu)
{
    if(done)return EXCP_INTERRUPT;
    CHECK(++calls<1000);bql_lock();
    if(!initialized){initial(cpu);initialized=true;}
    if(!ready) {
        if(phase==2) {
            ((uint8_t *)memory_region_get_ram_ptr(&a))[0]=7;
            CHECK(lq_tcg_arm_invalidate(cpu,RAM,2)==0);
        }
        if(phase==5) {
            ((uint8_t *)memory_region_get_ram_ptr(&rom))[0]=9;
            CHECK(lq_tcg_arm_invalidate(cpu,ROM,2)==0);
        }
        ARM_CPU(cpu)->env.regs[15]=phase==1||phase==3 ? ALIAS : phase>=4 ? ROM : RAM;
        ARM_CPU(cpu)->env.regs[0]=0;ready=true;
    }
    bql_unlock();CHECK(lq_tcg_arm_invalidate(cpu,RAM,2)==-EINVAL);
    LqTcgPreparedResult result;
    CHECK(lq_tcg_run_prepared(cpu,2-delivered,__real_tcg_cpu_exec,&result));
    delivered+=result.slots;CHECK(delivered<=2);
    if(delivered==2) {
        unsigned value=ARM_CPU(cpu)->env.regs[0],expected=phase<2 ? 1 : phase<4 ? 7 : phase==4 ? 3 : 9;
        printf("TCG invalidate row: phase=%u r0=%u expected=%u pc=%u\n",phase,value,expected,ARM_CPU(cpu)->env.regs[15]);fflush(stdout);
        CHECK(value==expected&&!callbacks);
        ready=false;delivered=0;
        if(++phase==6) {
            CHECK(invalidations==4);
            CHECK(starts[2]==memory_region_get_ram_addr(&a)&&ends[2]==starts[2]+1);
            CHECK(starts[3]==memory_region_get_ram_addr(&rom)&&ends[3]==starts[3]+1);
            done=true;bql_lock();qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);bql_unlock();
        }
    }
    return result.exception;
}
int qemu_default_main(void)
{
    int status=qemu_main_loop();qemu_cleanup(status);CHECK(done);
    printf("TCG invalidate: checks=%u phases=6 physical=1 alias=1 rom=1 spanning=1 refused_without_effect=1 callbacks=0\n",checks);return status;
}
int(*qemu_main)(void)=qemu_default_main;
int main(int argc,char **argv)
{
    qemu_init(argc,argv);CHECK(first_cpu&&!CPU_NEXT(first_cpu));
    const char *mode=getenv("LQEMU_TCG_INVALIDATE_CONTROL");
    control=mode&&!strcmp(mode,"drop") ? 1 : mode&&!strcmp(mode,"guest-address") ? 2 : 0;
    CHECK(lq_tcg_arm_invalidate(first_cpu,RAM,2)==-EINVAL);
    Error *error=NULL;
    CHECK(memory_region_init_ram_nomigrate(&a,NULL,"invalidate-a",4096,&error));
    CHECK(memory_region_init_ram_nomigrate(&b,NULL,"invalidate-b",4096,&error));
    CHECK(memory_region_init_rom_nomigrate(&rom,NULL,"invalidate-rom",4096,&error));
    memory_region_init_io(&io,NULL,&ops,NULL,"invalidate-io",4096);
    memory_region_init_alias(&alias,NULL,"invalidate-alias",&a,0,4096);
    memory_region_add_subregion(get_system_memory(),RAM,&a);memory_region_add_subregion(get_system_memory(),RAM+4096,&b);
    memory_region_add_subregion(get_system_memory(),RAM+8192,&io);memory_region_add_subregion(get_system_memory(),ROM,&rom);
    memory_region_add_subregion(get_system_memory(),ALIAS,&alias);
    memcpy(memory_region_get_ram_ptr(&a),(uint8_t[]){1,0x20,0xfe,0xe7},4);
    memcpy(memory_region_get_ram_ptr(&rom),(uint8_t[]){3,0x20,0xfe,0xe7},4);
    ARM_CPU(first_cpu)->env.thumb=1;vm_start();return qemu_default_main();
}
