/* Real descriptor/instance ownership path. SPDX-License-Identifier: GPL-3.0-or-later */
#include "arm_instance.h"
static LqTcgArmInstance *instance;
static FlatView *instance_view;
static Object *instance_pin;
static unsigned instance_reads,instance_writes,instance_stage,instance_slices;
static int64_t instance_origin;
static void *instance_foreign_exit(void *opaque)
{
    return (void *)(uintptr_t)lq_tcg_arm_instance_request_exit(opaque);
}
static void instance_access(uint64_t cycle,bool write)
{
    CHECK(cycle==(write?3:4));
    uint64_t absolute=(instance_stage==2?9:0)+cycle+1;
    int64_t elapsed=icount_cpu_time_ns(current_cpu)-instance_origin;
    CHECK(elapsed==(int64_t)(absolute*62500/1000));
    printf("ARM instance MMIO: phase=%u write=%u cycle=%" PRIu64 " ns=%" PRId64 "\n",instance_stage,write,cycle,elapsed);
}
static uint32_t instance_read(void *opaque,uint32_t address,unsigned size,uint64_t cycle,LqMmioResult *result)
{
    CHECK(address==0x40000000 && size==4);instance_access(cycle,false);++instance_reads;return 99;
}
static void instance_write(void *opaque,uint32_t address,uint32_t value,unsigned size,uint64_t cycle,LqMmioResult *result)
{
    CHECK(address==0x40000000 && size==4 && value==42);instance_access(cycle,true);++instance_writes;
}
#include "tcg-arm-empty-rollback-test.inc"
#include "tcg-arm-failed-owner-test.inc"
static void instance_board(MachineState *machine)
{
    CHECK(bql_locked() && !first_cpu);
    Error *error=NULL;LqCpuHost host={NULL,instance_read,instance_write};
    if(failed_owner_mode){failed_owner_board(machine,&host);return;}
    if(empty_rollback_mode)instance_empty_rollbacks(machine,&host);
    CHECK(!lq_tcg_arm_instance_new(OBJECT(machine),"invalid",chip_profile_legacy,sizeof(chip_profile_legacy),&host,&error));
    CHECK(error && !object_property_find(OBJECT(machine),"invalid") && !first_cpu);error_free(error);error=NULL;
    LqCpuHost invalid=host;invalid.mmio_write=NULL;
    CHECK(!lq_tcg_arm_instance_new(OBJECT(machine),"invalid",chip_profile_image,sizeof(chip_profile_image),&invalid,&error));
    CHECK(error && !object_property_find(OBJECT(machine),"invalid"));error_free(error);error=NULL;
    LqTcgArmInstance *fresh=lq_tcg_arm_instance_new(OBJECT(machine),"fresh-instance",chip_profile_image,sizeof(chip_profile_image),&host,&error);
    CHECK(fresh && !error && lq_tcg_arm_instance_phase(fresh)==LQ_ARM_INSTANCE_FRESH);
    qatomic_set(&watched_free[17],(uintptr_t)fresh);
    CHECK(!lq_tcg_arm_instance_request_exit(fresh));
    CHECK(lq_tcg_arm_instance_discard_fresh(&fresh)==0 && !fresh && qatomic_read(&observed_free[17])==1);
    CHECK(lq_tcg_arm_instance_discard_fresh(&fresh)==0 && !object_property_find(OBJECT(machine),"fresh-instance"));
    uint8_t *image=g_memdup2(chip_profile_image,sizeof(chip_profile_image));
    instance=lq_tcg_arm_instance_new(OBJECT(machine),"core",image,sizeof(chip_profile_image),&host,&error);
    CHECK(instance && !error);memset(image,0,sizeof(chip_profile_image));g_free(image);
    CHECK(lq_tcg_arm_instance_realize(instance,&error)==0 && !error);
    core=lq_tcg_arm_instance_core(instance);CPUState *cpu=lq_tcg_arm_core_cpu(core);
    CHECK(cpu && first_cpu==cpu && clock_get_hz(lq_tcg_arm_core_clock(core))==16000000);
    for(unsigned i=0;i<NUM_GTIMERS;++i) {
        CHECK(ARM_CPU(cpu)->gt_timer[i]);
        qatomic_set(&watched_free[19+i],(uintptr_t)ARM_CPU(cpu)->gt_timer[i]);
    }
    CHECK(!strcmp(object_get_typename(OBJECT(cpu)),ARM_CPU_TYPE_NAME("cortex-m4")));
    CHECK(ARM_CPU(cpu)->env.nvic->num_irq==112 && ARM_CPU(cpu)->env.nvic->num_prio_bits==4);
    CHECK(lq_tcg_arm_instance_discard_fresh(&instance)==-EBUSY && instance);
    CHECK(lq_tcg_arm_instance_attach(instance)==-EINVAL);
    CHECK(!lq_tcg_arm_instance_request_exit(instance));
    fresh=lq_tcg_arm_instance_new(OBJECT(machine),"busy-instance",chip_profile_image,sizeof(chip_profile_image),&host,&error);
    CHECK(fresh && !error && lq_tcg_arm_instance_realize(fresh,&error)==-EBUSY && error);
    CHECK(lq_tcg_arm_instance_phase(fresh)==LQ_ARM_INSTANCE_FRESH);error_free(error);error=NULL;
    CHECK(lq_tcg_arm_instance_discard_fresh(&fresh)==0 && !fresh && first_cpu==cpu);
    qatomic_set(&watched_free[0],(uintptr_t)cpu);qatomic_set(&watched_free[4],(uintptr_t)core);
    qatomic_set(&watched_free[18],(uintptr_t)instance);
    flash_data=g_malloc0(4096);ram_data=g_malloc0(128*1024);
    qatomic_set(&watched_free[11],(uintptr_t)flash_data);qatomic_set(&watched_free[12],(uintptr_t)ram_data);
    stl_le_p(flash_data,0x2001f000);stl_le_p(flash_data+4,0x101);stl_le_p(flash_data+64,0x201);
    const uint8_t code[]={41,0x20,1,0x30,4,0x49,8,0x60,0x0a,0x68,0x30,0xbf,1,0x34,0xfe,0xe7};
    const uint8_t handler[]={1,0x35,0x70,0x47};
    memcpy(flash_data+0x100,code,sizeof(code));memcpy(flash_data+0x200,handler,sizeof(handler));stl_le_p(flash_data+0x118,0x40000000);
    printf("ARM instance created: descriptorCopied=1 preflightDiscard=1 hz=16000000 irqs=96 priority=4 board=0\n");
}
static LqTcgArmRunResult instance_run_to(unsigned instructions,LqStop stop)
{
    unsigned delivered=0;LqTcgArmRunResult result;
    for(unsigned attempts=0;attempts<16;++attempts) {
        CHECK(lq_tcg_arm_instance_run(instance,instructions-delivered,__real_tcg_cpu_exec,&result)==0 && result.has_stop);
        ++instance_slices;CHECK(result.result.cycles==result.result.instructions);
        delivered+=result.result.instructions;total_guest+=result.result.instructions;
        CHECK(delivered<=instructions);
        if(result.result.stop==stop) {CHECK(delivered==instructions);return result;}
        CHECK(result.result.stop==LQ_STOP_EXIT || result.result.stop==LQ_STOP_BUDGET);
    }
    abort();
}
static int instance_execute(CPUState *cpu)
{
    if(failed_owner_mode)return failed_owner_execute(cpu);
    if(done)return EXCP_INTERRUPT;
    CHECK(instance && cpu==lq_tcg_arm_core_cpu(core));
    bql_lock();CHECK(lq_tcg_arm_instance_attach(instance)==0);bql_unlock();
    CHECK(lq_tcg_arm_instance_map(instance,0,4096,flash_data,5)==0);
    CHECK(lq_tcg_arm_instance_map(instance,0x20000000,128*1024,ram_data,7)==0);
    CHECK(lq_tcg_arm_instance_map(instance,0x40000000,4,NULL,3)==0);
    CHECK(lq_tcg_arm_instance_map(instance,0,4,ram_data,3)==-EEXIST);
    CHECK(lq_tcg_arm_instance_reset(instance,LQ_RESET_POWER)==0);
    CHECK(!lq_tcg_arm_instance_cycles(instance));instance_origin=icount_cpu_time_ns(cpu);
    QemuThread requester;
    qemu_thread_create(&requester,"instance-request-exit",instance_foreign_exit,instance,QEMU_THREAD_JOINABLE);
    CHECK(qemu_thread_join(&requester)==(void *)(uintptr_t)1);
    LqTcgArmRunResult requested;
    CHECK(lq_tcg_arm_instance_run(instance,0,slice_never,&requested)==0 && requested.has_stop &&
          requested.result.stop==LQ_STOP_EXIT && !requested.result.cycles && !requested.result.instructions);
    puts("ARM instance exit: foreign=accepted zeroBudget=exit");
    instance_run_to(6,LQ_STOP_SLEEP);
    CHECK(lq_tcg_arm_instance_cycles(instance)==6 && ARM_CPU(cpu)->env.regs[2]==99 && cpu->halted);
    LqTcgArmRunResult zero;
    CHECK(lq_tcg_arm_instance_run(instance,0,slice_never,&zero)==0 && zero.result.stop==LQ_STOP_SLEEP && !zero.result.instructions);
    bql_lock();write32(cpu,0xe000e100,1);CHECK(lq_tcg_arm_set_irq(cpu,0,true));CHECK(lq_tcg_arm_set_irq(cpu,0,false));bql_unlock();
    instance_stage=1;instance_run_to(3,LQ_STOP_BUDGET);
    CHECK(lq_tcg_arm_instance_cycles(instance)==9 && ARM_CPU(cpu)->env.regs[4]==1 && ARM_CPU(cpu)->env.regs[5]==1);
    ram_data[0]=0xa5;CHECK(lq_tcg_arm_instance_reset(instance,LQ_RESET_POWER)==0 && ram_data[0]==0xa5);
    instance_stage=2;instance_run_to(6,LQ_STOP_SLEEP);
    CHECK(total_guest==15 && instance_reads==2 && instance_writes==2);
    bql_lock();
    instance_view=address_space_get_flatview(cpu->as);CHECK(instance_view);
    instance_pin=OBJECT(core);object_ref(instance_pin);
    CHECK(lq_tcg_arm_instance_try_dispose(&instance)==-EBUSY);
    CHECK(lq_tcg_arm_instance_close_owner(instance)==0);
    CHECK(lq_tcg_arm_instance_close_owner(instance)==0 && lq_tcg_arm_instance_phase(instance)==LQ_ARM_INSTANCE_OWNER_CLOSED);
    bql_unlock();
    CHECK(lq_tcg_arm_instance_run(instance,1,slice_never,&zero)==-EBUSY);
    CHECK(lq_tcg_arm_instance_map(instance,0x50000000,4,NULL,3)==-EBUSY);
    for(unsigned i=0;i<10000;++i)CHECK(!lq_tcg_arm_instance_request_exit(instance));
    CHECK(!qatomic_read(&observed_free[0]) && !qatomic_read(&observed_free[4]) && !qatomic_read(&observed_free[18]));
    printf("ARM instance owner: closed=1 late=10000 guest=15 mmio=4 reset=1\n");
    bql_lock();done=true;qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);bql_unlock();return EXCP_INTERRUPT;
}
static void instance_finish_host(void)
{
    if(failed_owner_mode){failed_owner_finish_host();return;}
    CHECK(instance && !current_cpu && lqemu_inproc_vcpu_exited());
    int status=-EAGAIN;int64_t deadline=g_get_monotonic_time()+5000000;
    do {
        bql_lock();status=lq_tcg_arm_instance_try_dispose(&instance);bql_unlock();
        CHECK(instance && (status==-EAGAIN || status==-EBUSY));
        if(lq_tcg_arm_instance_phase(instance)==LQ_ARM_INSTANCE_CPU_RELEASED)break;
        CHECK(g_get_monotonic_time()<deadline);g_usleep(1000);
    } while(true);
    CHECK(qatomic_read(&observed_free[0])==1 && !qatomic_read(&observed_free[18]));
    for(unsigned i=0;i<NUM_GTIMERS;++i)CHECK(qatomic_read(&observed_free[19+i])==(empty_rollback_mode?2:1));
    printf("ARM instance CPU timers: freed=5 callbacksDetached=1\n");
    for(unsigned i=0;i<1000;++i)CHECK(!lq_tcg_arm_instance_request_exit(instance));
    puts("ARM instance exit: afterCpuFree=1000 rejected=1");
    CHECK(!qatomic_read(&observed_free[4]) && !qatomic_read(&observed_free[11]) && !qatomic_read(&observed_free[12]));
    bql_lock();CHECK(lq_tcg_arm_instance_try_dispose(&instance)==-EAGAIN);flatview_unref(instance_view);instance_view=NULL;bql_unlock();
    deadline=g_get_monotonic_time()+5000000;
    do {
        bql_lock();status=lq_tcg_arm_instance_try_dispose(&instance);bql_unlock();
        CHECK(instance && (status==-EAGAIN || status==-EBUSY));
        if(status==-EBUSY)break;
        CHECK(g_get_monotonic_time()<deadline);g_usleep(1000);
    } while(true);
    CHECK(!qatomic_read(&observed_free[4]) && !qatomic_read(&observed_free[18]));
    bql_lock();object_unref(instance_pin);instance_pin=NULL;bql_unlock();
    deadline=g_get_monotonic_time()+5000000;
    do {
        bql_lock();status=lq_tcg_arm_instance_try_dispose(&instance);bql_unlock();
        if(!status)break;
        CHECK(status==-EAGAIN || status==-EBUSY);CHECK(g_get_monotonic_time()<deadline);g_usleep(1000);
    } while(true);
    CHECK(!instance && !first_cpu && qatomic_read(&observed_free[4])==1 && qatomic_read(&observed_free[18])==1);
    core=NULL;
    CHECK(ram_data[0]==0xa5 && flash_data[0x100]==41);
    CHECK(!qatomic_read(&observed_free[11]) && !qatomic_read(&observed_free[12]));
    g_free(flash_data);g_free(ram_data);flash_data=ram_data=NULL;
    CHECK(qatomic_read(&observed_free[11])==1 && qatomic_read(&observed_free[12])==1);
    bql_lock();CHECK(lq_tcg_arm_instance_try_dispose(&instance)==0);bql_unlock();
    printf("ARM instance host: cpuFreed=1 mapPin=waited corePin=refused graphFreed=1 instanceFreed=1 buffersFreed=2\n");
}
