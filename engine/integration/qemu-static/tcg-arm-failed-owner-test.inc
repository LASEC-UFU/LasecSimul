/* Terminal shutdown after CPU realization and native NVIC refusal.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "hw/ptimer.h"
static bool failed_owner_mode;
static unsigned failed_stage=5,failed_mapped;
static bool failed_ptimer,failed_has_dwt;
static Object *failed_cpu_pin;
static void failed_owner_board(MachineState *machine,const LqCpuHost *host)
{
    Error *error=NULL;
    instance=lq_tcg_arm_instance_new(OBJECT(machine),"core",chip_profile_image,sizeof(chip_profile_image),host,&error);
    CHECK(instance && !error);core=lq_tcg_arm_instance_core(instance);
    empty_fault=failed_stage;
    CHECK(lq_tcg_arm_instance_realize(instance,&error)==-EIO && error && !empty_fault);
    CHECK(strstr(error_get_pretty(error),failed_stage==5?"exceeds NVIC maximum":"injected"));error_free(error);
    CPUState *cpu=lq_tcg_arm_core_failed_cpu(core);
    CHECK(cpu && first_cpu==cpu && cpu->created && cpu->as && cpu->cpu_ases_count==1);
    CHECK(lq_tcg_arm_instance_phase(instance)==LQ_ARM_INSTANCE_FAILED && !lq_tcg_arm_core_cpu(core));
    CHECK(lq_tcg_arm_instance_close_failed_owner(instance)==-EPERM);
    CHECK(lq_tcg_arm_instance_rollback_registered(&instance)==-ENOTSUP && instance);
    CHECK(!lq_tcg_arm_instance_request_exit(instance));
    if(empty_check_started)CHECK(lq_tcg_empty_io_cleanup_begin()==-EBUSY);
    CHECK(qdev_is_realized(DEVICE(cpu))==(failed_stage!=11));
    if(failed_stage==11) {
        CHECK(lqemu_vmstate_opaque_entries(cpu)==2 && lqemu_arm_mpu_storage(cpu,false)==96);
        qatomic_set(&watched_free[26],(uintptr_t)cpu->tb_jmp_cache);
        unsigned slots=cpu->cpu_ases_count;cpu->cpu_ases_count=0;
        CHECK(lq_tcg_arm_instance_prepare_failed(instance)==-ENOTSUP);
        CHECK(lq_tcg_arm_core_memory(core)->container && OBJECT(OBJECT(cpu)->parent)->parent);
        cpu->cpu_ases_count=slots;
        failed_cpu_pin=OBJECT(cpu);object_ref(failed_cpu_pin);
        puts("ARM failed CPU: qdevRealized=0 created=1 as=1 vmstate=2 mpuBytes=96 incompleteAs=refused");
    }
    ARMv7MState *system=ARMV7M(OBJECT(cpu)->parent);
    failed_ptimer=system->systick[M_REG_NS].ptimer!=NULL;
    failed_has_dwt=OBJECT(&system->dwt)->class!=NULL;
    CHECK(failed_ptimer==(failed_stage>=7 && failed_stage<=10) && failed_has_dwt==(failed_stage>=8 && failed_stage<=10));
    CHECK(qdev_is_realized(DEVICE(&system->nvic))==(failed_stage>=6 && failed_stage<=10));
    CHECK(qdev_is_realized(DEVICE(&system->systick[M_REG_NS]))==(failed_stage>=8 && failed_stage<=10));
    if(failed_has_dwt)CHECK(qdev_is_realized(DEVICE(&system->dwt))==(failed_stage==10));
    MemoryRegion *region;failed_mapped=0;
    QTAILQ_FOREACH(region,&system->container.subregions,subregions_link)++failed_mapped;
    CHECK(failed_mapped==((failed_stage==5 || failed_stage==11)?1:failed_stage<=7?3:failed_stage<=9?4:6));
    if(failed_ptimer) {
        ptimer_state *timer=system->systick[M_REG_NS].ptimer;
        qatomic_set(&watched_free[25],(uintptr_t)timer);
        ptimer_transaction_begin(timer);ptimer_set_period(timer,1000);ptimer_set_count(timer,1000000);
        ptimer_run(timer,0);ptimer_transaction_commit(timer);
    }
    CHECK(lq_tcg_arm_instance_prepare_failed(instance)==0);
    CHECK(lq_tcg_arm_instance_prepare_failed(instance)==0);
    CHECK(cpu->as && lq_tcg_arm_core_memory(core)->container);
    CHECK(!OBJECT(system)->parent && !DEVICE(system)->parent_bus && !DEVICE(&system->nvic)->parent_bus);
    CHECK(!qdev_is_realized(DEVICE(&system->nvic)) && !qdev_is_realized(DEVICE(&system->systick[M_REG_NS])));
    if(failed_has_dwt)CHECK(!qdev_is_realized(DEVICE(&system->dwt)));
    qatomic_set(&watched_free[0],(uintptr_t)cpu);qatomic_set(&watched_free[4],(uintptr_t)core);
    qatomic_set(&watched_free[18],(uintptr_t)instance);
    for(unsigned i=0;i<NUM_GTIMERS;++i)qatomic_set(&watched_free[19+i],(uintptr_t)ARM_CPU(cpu)->gt_timer[i]);
    instance_pin=OBJECT(core);object_ref(instance_pin);
    if(failed_stage==5)puts("ARM failed owner: nativeNvicRefusal=1 cpuRealized=1 as=1 vcpu=1 published=0");
    printf("ARM partial devices: stage=%u regions=%u ptimer=%u dwt=%u retained=1\n",failed_stage,failed_mapped,failed_ptimer,failed_has_dwt);
    puts("ARM failed owner: prepared=1 memoryPreserved=1 unpublished=1");
}
static int failed_owner_execute(CPUState *cpu)
{
    if(done)return EXCP_INTERRUPT;
    bql_lock();CHECK(cpu==lq_tcg_arm_core_failed_cpu(core));
    CHECK(!cpu->halted && !cpu->stopped && !icount_get_raw());
    LqTcgArmRunResult unchanged={0};
    CHECK(lq_tcg_arm_instance_run(instance,1,__real_tcg_cpu_exec,&unchanged)==-EBUSY);
    CHECK(lq_tcg_arm_instance_attach(instance)==-EINVAL);
    CHECK(lq_tcg_arm_instance_close_failed_owner(instance)==0);
    CHECK(lq_tcg_arm_instance_close_failed_owner(instance)==0);
    CHECK(lq_tcg_arm_instance_phase(instance)==LQ_ARM_INSTANCE_OWNER_CLOSED);
    CHECK(cpu->stop && !icount_get_raw() && !instance_reads && !instance_writes);
    CHECK(!cpu->as && !cpu->cpu_ases && !cpu->cpu_ases_count);
    ARMv7MState *system=ARMV7M(OBJECT(cpu)->parent);
    /* The CPU's QOM parent remains the retained embedded system. */
    CHECK(!lq_tcg_arm_core_memory(core)->container);
    CHECK(QTAILQ_EMPTY(&system->container.subregions));
    CHECK(!system->systick[M_REG_NS].ptimer && qatomic_read(&observed_free[25])==(failed_ptimer?1:0));
    CHECK(!system->systick[M_REG_NS].cpuclk->callback && !system->systick[M_REG_NS].refclk->callback);
    if(failed_has_dwt)CHECK(!system->dwt.cpuclk->callback);
    printf("ARM partial devices: stage=%u overlaysRemoved=%u ptimerFreed=%u dwtClockClosed=%u\n",failed_stage,failed_mapped,failed_ptimer,failed_has_dwt);
    for(unsigned i=0;i<NUM_GTIMERS;++i)CHECK(!ARM_CPU(cpu)->gt_timer[i] && qatomic_read(&observed_free[19+i])==1);
    for(unsigned i=0;i<10000;++i)CHECK(!lq_tcg_arm_instance_request_exit(instance));
    CHECK(!qatomic_read(&observed_free[0]) && !qatomic_read(&observed_free[4]) && !qatomic_read(&observed_free[18]));
    done=true;qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);
    puts("ARM failed owner: closed=1 asDetached=1 timersFreed=5 guest=0 late=10000");
    puts("ARM failed owner: awakeParked=1 nativeInstructions=0 hostMmio=0");
    bql_unlock();return EXCP_INTERRUPT;
}
static void failed_owner_finish_host(void)
{
    CHECK(instance && !current_cpu && lqemu_inproc_vcpu_exited());
    int status;int64_t deadline=g_get_monotonic_time()+5000000;
    if(failed_cpu_pin) {
        do {
            bql_lock();status=lq_tcg_arm_instance_try_dispose(&instance);bql_unlock();
            CHECK(instance && (status==-EAGAIN || status==-EBUSY));
            if(status==-EBUSY && lq_tcg_arm_instance_phase(instance)==LQ_ARM_INSTANCE_CPU_RETIRED)break;
            CHECK(g_get_monotonic_time()<deadline);g_usleep(1000);
        } while(true);
        CPUState *cpu=CPU(failed_cpu_pin);
        CHECK(!first_cpu && !qdev_is_realized(DEVICE(cpu)) && !cpu->as && !cpu->tb_jmp_cache);
        CHECK(!lqemu_vmstate_opaque_entries(cpu) && !qatomic_read(&observed_free[0]));
        CHECK(qatomic_read(&observed_free[26])==1 && lqemu_arm_mpu_storage(cpu,false)==96);
        bql_lock();object_unref(failed_cpu_pin);failed_cpu_pin=NULL;bql_unlock();
        puts("ARM failed CPU: vmstate=0 cacheFreed=1 list=0 cpuPin=refused mpuRetained=96");
    }
    do {
        bql_lock();status=lq_tcg_arm_instance_try_dispose(&instance);bql_unlock();
        CHECK(instance && (status==-EAGAIN || status==-EBUSY));
        if(lq_tcg_arm_instance_phase(instance)==LQ_ARM_INSTANCE_CPU_RELEASED)break;
        CHECK(g_get_monotonic_time()<deadline);g_usleep(1000);
    } while(true);
    CHECK(qatomic_read(&observed_free[0])==1 && !qatomic_read(&observed_free[4]) && !qatomic_read(&observed_free[18]));
    while(status!=-EBUSY) {
        bql_lock();status=lq_tcg_arm_instance_try_dispose(&instance);bql_unlock();
        CHECK(instance && (status==-EAGAIN || status==-EBUSY));
        CHECK(g_get_monotonic_time()<deadline);if(status==-EAGAIN)g_usleep(1000);
    }
    for(unsigned i=0;i<1000;++i)CHECK(!lq_tcg_arm_instance_request_exit(instance));
    bql_lock();object_unref(instance_pin);instance_pin=NULL;bql_unlock();
    do {
        bql_lock();status=lq_tcg_arm_instance_try_dispose(&instance);bql_unlock();
        if(!status)break;
        CHECK(status==-EAGAIN || status==-EBUSY);CHECK(g_get_monotonic_time()<deadline);g_usleep(1000);
    } while(true);
    CHECK(!instance && !first_cpu && qatomic_read(&observed_free[4])==1 && qatomic_read(&observed_free[18])==1);
    CHECK(!icount_get_raw());
    core=NULL;
    if(empty_check_started) {
        bql_lock();CHECK(lq_tcg_empty_io_cleanup_begin()==-EBUSY);bql_unlock();
        puts("ARM empty runtime history: pendingCpu=refused startedOwner=refused graphs=0 cpu=0");
    }
    puts("ARM failed owner: cpuFreed=1 graphFreed=1 instanceFreed=1 corePin=refused");
    puts("ARM failed owner: afterCpuFree=1000 rejected=1 nativeInstructions=0");
}
