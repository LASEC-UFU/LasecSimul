/* CPU construction without the legacy STM32 machine, then real Thumb/MMIO/IRQ.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu-main.h"
#include "qemu/module.h"
#include "qemu/main-loop.h"
#include "hw/boards.h"
#include "hw/clock.h"
#include "hw/arm/armv7m.h"
#include "target/arm/cpu.h"
#include "exec/address-spaces.h"
#include "sysemu/runstate.h"
#include "sysemu/sysemu.h"
#include "sysemu/cpu-timers.h"
#include "arm_core.h"
#include "arm_irq.h"
#include "arm_reset.h"

static LqTcgArmCore *core;
static LqTcgHostIo io;
static LqTcgArmRunner runner;
static LqTcgHostRegion host_region;
static MemoryRegion flash, ram, mmio;
static uint8_t *flash_data, *ram_data;
static unsigned checks, phase, calls, reads, writes;
static uint64_t delivered, total_guest;
static bool initialized, done;
static int64_t origin;
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"ARM core check %d: %s\n",__LINE__,#x);abort(); } ++checks; } while (0)
int __real_tcg_cpu_exec(CPUState *);
int __wrap_tcg_cpu_exec(CPUState *);

static void write32(CPUState *cpu, uint32_t address, uint32_t value)
{
    uint8_t bytes[4];stl_le_p(bytes,value);
    CHECK(address_space_write(cpu_get_address_space(cpu,0),address,MEMTXATTRS_UNSPECIFIED,bytes,4)==MEMTX_OK);
}
static void access_time(uint64_t cycle, bool write)
{
    uint64_t expected = write ? 3 : 4;
    CHECK(cycle==expected);
    uint64_t absolute = (phase==2 ? 9 : 0) + cycle + 1;
    int64_t now = icount_cpu_time_ns(current_cpu);
    CHECK(now==origin+(int64_t)(absolute*62500/1000));
    printf("ARM core MMIO: phase=%u write=%u cycle=%" PRIu64 " ns=%" PRId64 "\n",phase,write,cycle,now-origin);
}
static uint32_t read_host(void *o, uint32_t address, unsigned size, uint64_t cycle, LqMmioResult *result)
{
    CHECK(address==0x40000000 && size==4);access_time(cycle,false);++reads;return 99;
}
static void write_host(void *o, uint32_t address, uint32_t value, unsigned size, uint64_t cycle, LqMmioResult *result)
{
    CHECK(address==0x40000000 && size==4 && value==42);access_time(cycle,true);++writes;
}
static void board_init(MachineState *machine)
{
    CHECK(!first_cpu && bql_locked());
    LqTcgArmCoreConfig cfg={"cortex-m4f",16000000,96,4};
    Error *error=NULL;
    LqTcgArmCore *fresh=lq_tcg_arm_core_new(OBJECT(machine),"rejected",&error);
    CHECK(fresh && !error && !lq_tcg_arm_core_cpu(fresh));
    CHECK(!lq_tcg_arm_core_new(OBJECT(machine),"rejected",&error) && error);
    error_free(error);error=NULL;
    for (unsigned i=0;i<5;++i) {
        LqTcgArmCoreConfig invalid=cfg;
        if(i==0) invalid.model="unknown";
        if(i==1) invalid.clock_hz=0;
        if(i==2) invalid.clock_hz=UINT64_MAX;
        if(i==3) invalid.external_irqs=UINT_MAX;
        if(i==4) invalid.priority_bits=2;
        CHECK(lq_tcg_arm_core_realize(fresh,&invalid,&error)<0);
        CHECK(error && !first_cpu && !lq_tcg_arm_core_cpu(fresh));
        error_free(error);error=NULL;
    }
    CHECK(lq_tcg_arm_core_discard_unrealized(fresh)==0);
    CHECK(!object_property_find(OBJECT(machine),"rejected"));
    core=lq_tcg_arm_core_new(OBJECT(machine),"core",&error);CHECK(core && !error);
    flash_data=g_malloc0(4096);ram_data=g_malloc0(128*1024);
    stl_le_p(flash_data,0x2001f000);stl_le_p(flash_data+4,0x101);
    stl_le_p(flash_data+64,0x201);
    const uint8_t code[]={41,0x20,1,0x30,4,0x49,8,0x60,0x0a,0x68,0x30,0xbf,1,0x34,0xfe,0xe7};
    const uint8_t handler[]={1,0x35,0x70,0x47};
    memcpy(flash_data+0x100,code,sizeof(code));memcpy(flash_data+0x200,handler,sizeof(handler));
    stl_le_p(flash_data+0x118,0x40000000);
    memory_region_init_ram_ptr(&flash,OBJECT(machine),"core.flash",4096,flash_data);
    memory_region_set_readonly(&flash,true);
    memory_region_init_ram_ptr(&ram,OBJECT(machine),"core.ram",128*1024,ram_data);
    memory_region_add_subregion(lq_tcg_arm_core_memory(core),0,&flash);
    memory_region_add_subregion(lq_tcg_arm_core_memory(core),0x20000000,&ram);
    CHECK(lq_tcg_arm_core_discard_unrealized(core)==-EBUSY);
    CHECK(lq_tcg_arm_core_realize(core,&cfg,&error)==0 && !error);
    CPUState *cpu=lq_tcg_arm_core_cpu(core);
    CHECK(cpu && first_cpu==cpu && !CPU_NEXT(cpu));
    CHECK(!strcmp(object_get_typename(OBJECT(cpu)),ARM_CPU_TYPE_NAME("cortex-m4")));
    CHECK(clock_get_hz(lq_tcg_arm_core_clock(core))==16000000);
    CHECK(ARM_CPU(cpu)->env.nvic->num_irq==112 && ARM_CPU(cpu)->env.nvic->num_prio_bits==4);
    CHECK(ARM_CPU(cpu)->env.regs[15]==0x100 && ARM_CPU(cpu)->env.regs[13]==0x2001f000);
    CHECK(lq_tcg_arm_core_discard_unrealized(core)==-EBUSY);
    CHECK(lq_tcg_arm_core_realize(core,&cfg,&error)==-EBUSY);
    LqTcgArmCore *extra=lq_tcg_arm_core_new(OBJECT(machine),"extra",&error);CHECK(extra && !error);
    CHECK(lq_tcg_arm_core_realize(extra,&cfg,&error)==-EBUSY && error);
    error_free(error);error=NULL;
    CHECK(lq_tcg_arm_core_discard_unrealized(extra)==0 && first_cpu==cpu);
}
static void machine_class_init(ObjectClass *klass, void *data)
{
    MachineClass *mc=MACHINE_CLASS(klass);
    mc->desc="LQEMU owned ARM core construction probe";mc->init=board_init;
    mc->max_cpus=1;mc->default_cpus=1;mc->default_ram_size=0;
    mc->default_cpu_type=ARM_CPU_TYPE_NAME("cortex-m4");
}
static void register_machine(void)
{
    static const TypeInfo info={.name=MACHINE_TYPE_NAME("lqemu-core-probe"),.parent=TYPE_MACHINE,
                              .class_init=machine_class_init};
    type_register_static(&info);
}
type_init(register_machine)

int __wrap_tcg_cpu_exec(CPUState *cpu)
{
    if(done)return EXCP_INTERRUPT;
    CHECK(cpu==lq_tcg_arm_core_cpu(core) && ++calls<16);
    bql_lock();
    if(!initialized) {
        LqCpuHost host={NULL,read_host,write_host};
        CHECK(lq_tcg_host_io_init(&io,cpu,&host));CHECK(lq_tcg_arm_runner_init(&runner,&io)==0);
        CHECK(lq_tcg_host_region_init(&host_region,&io,0x40000000,4,3));
        memory_region_init_io(&mmio,OBJECT(current_machine),&lq_tcg_host_region_ops,&host_region,"core.mmio",4);
        memory_region_add_subregion(lq_tcg_arm_core_memory(core),0x40000000,&mmio);
        origin=qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
        initialized=true;
    }
    bql_unlock();
    LqTcgArmRunResult answer;
    CHECK(lq_tcg_arm_run_resolved(&runner,phase==1?3-delivered:64,__real_tcg_cpu_exec,&answer)==0);
    bql_lock();
    CPUARMState *env=&ARM_CPU(cpu)->env;
    delivered+=answer.result.instructions;total_guest+=answer.result.instructions;
    fprintf(stderr,"ARM core slice: phase=%u stop=%u cycles=%" PRIu64 " instructions=%" PRIu64 " total=%" PRIu64 " pc=%u\n",
            phase,answer.result.stop,answer.result.cycles,answer.result.instructions,delivered,env->regs[15]);
    CHECK(delivered<=(phase==1?3:6));
    if(delivered<(phase==1?3:6)) {
        CHECK(answer.result.stop==LQ_STOP_EXIT && answer.result.cycles==answer.result.instructions);
        CHECK(io.cycles==(phase==1?6:0)+delivered);
        bql_unlock();return answer.native.exception;
    }
    if(phase==0 || phase==2) {
        CHECK(answer.result.stop==LQ_STOP_SLEEP && delivered==6 && io.cycles==6);
        CHECK(env->regs[0]==42 && env->regs[2]==99 && env->regs[4]==0 && env->regs[5]==0);
        CHECK(env->regs[15]==0x10c && cpu->halted);
        if(phase==0) {
            write32(cpu,0xe000e100,1);
            CHECK(lq_tcg_arm_set_irq(cpu,0,true));CHECK(lq_tcg_arm_set_irq(cpu,0,false));
        } else {
            CHECK(reads==2 && writes==2);
            CHECK(total_guest==15);
            CHECK(lq_tcg_exit_gate_close(&runner.exit_gate));CHECK(lq_tcg_exit_gate_detach(&runner.exit_gate));
            CHECK(lq_tcg_arm_core_discard_unrealized(core)==-EBUSY);
            done=true;qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);
        }
    } else {
        CHECK(delivered==3 && io.cycles==9);
        CHECK(env->regs[4]==1 && env->regs[5]==1 && env->regs[15]==0x10e && env->v7m.exception==0);
        ram_data[0]=0xa5;
        CHECK(lq_tcg_arm_reset(&runner,LQ_RESET_POWER)==0);
        CHECK(io.cycles==0 && ram_data[0]==0xa5 && env->regs[15]==0x100);
    }
    ++phase;delivered=0;bql_unlock();return EXCP_INTERRUPT;
}
int qemu_default_main(void)
{
    int status=qemu_main_loop();CHECK(done);qemu_cleanup(status);
    printf("ARM core: checks=%u constructed=1 legacy-board=0 rejected=5 guest=15 mmio=4 irq=1 reset=1 retained=1\n",checks);
    return status;
}
int (*qemu_main)(void)=qemu_default_main;
int main(int argc,char **argv)
{
    qemu_init(argc,argv);CHECK(core && first_cpu);vm_start();return qemu_default_main();
}
