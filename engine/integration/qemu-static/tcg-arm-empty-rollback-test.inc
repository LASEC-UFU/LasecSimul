/* Failed native realization before CPU realization, then same-runtime retry.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "hw/qdev-properties.h"
#include "accel/tcg/tb-jmp-cache.h"
static unsigned empty_fault;
static bool empty_rollback_mode;
bool __real_sysbus_realize(SysBusDevice *,Error **);
bool __wrap_sysbus_realize(SysBusDevice *,Error **);
void __real_qdev_prop_set_string(DeviceState *,const char *,const char *);
void __wrap_qdev_prop_set_string(DeviceState *,const char *,const char *);
bool __real_object_property_set_bool(Object *,const char *,bool,Error **);
bool __wrap_object_property_set_bool(Object *,const char *,bool,Error **);
static void (*fault_native_realize)(DeviceState *,Error **);
static void (*fault_cpu_realize)(DeviceState *,Error **);
static void fault_after_cpu_realize(DeviceState *device,Error **error)
{
    Error *local=NULL;void (*original)(DeviceState *,Error **)=fault_cpu_realize;
    original(device,&local);DEVICE_GET_CLASS(device)->realize=original;fault_cpu_realize=NULL;
    if(local)error_propagate(error,local);
    else error_setg(error,"injected CPU realization failure after AS/vCPU creation");
}
static void fault_after_native_realize(DeviceState *device,Error **error)
{
    Error *local=NULL;
    if(fault_native_realize)fault_native_realize(device,&local);
    if(local)error_propagate(error,local);
    else error_setg(error,"injected partial device realization failure");
}
bool __wrap_object_property_set_bool(Object *object,const char *name,bool value,Error **error)
{
    if(empty_fault==11 && !strcmp(name,"vfp") && object_dynamic_cast(object,TYPE_ARM_CPU)) {
        empty_fault=0;DeviceClass *klass=DEVICE_GET_CLASS(object);
        fault_cpu_realize=klass->realize;klass->realize=fault_after_cpu_realize;
    }
    if(empty_fault==4 && !strcmp(name,"vfp") && object_dynamic_cast(object,TYPE_ARM_CPU)) {
        empty_fault=0;ARM_CPU(object)->pmsav7_dregion=256;
    }
    if(empty_fault==3 && !strcmp(name,"vfp") && object_dynamic_cast(object,TYPE_ARM_CPU)) {
        empty_fault=0;error_setg(error,"injected CPU property refusal before CPU realization");return false;
    }
    return __real_object_property_set_bool(object,name,value,error);
}
bool __wrap_sysbus_realize(SysBusDevice *device,Error **error)
{
    bool systick=object_dynamic_cast(OBJECT(device),TYPE_SYSTICK)!=NULL;
    bool dwt=object_dynamic_cast(OBJECT(device),TYPE_ARMV7M_DWT)!=NULL;
    bool system=object_dynamic_cast(OBJECT(device),TYPE_ARMV7M)!=NULL;
    if((empty_fault==6 && systick) || (empty_fault==8 && dwt)) {
        empty_fault=0;error_setg(error,"injected refusal before later device realization");return false;
    }
    if((empty_fault==7 && systick) || (empty_fault==9 && dwt) || (empty_fault==10 && system)) {
        empty_fault=0;DeviceClass *klass=DEVICE_GET_CLASS(device);
        fault_native_realize=klass->realize;klass->realize=fault_after_native_realize;
        bool result=__real_sysbus_realize(device,error);
        klass->realize=fault_native_realize;fault_native_realize=NULL;return result;
    }
    if(empty_fault==5 && object_dynamic_cast(OBJECT(device),TYPE_NVIC)) {
        empty_fault=0;NVICState *nvic=NVIC(device);unsigned saved=nvic->num_irq;
        nvic->num_irq=NVIC_MAX_VECTORS;
        bool result=__real_sysbus_realize(device,error);nvic->num_irq=saved;return result;
    }
    if(empty_fault==1 && object_dynamic_cast(OBJECT(device),TYPE_ARMV7M)) {
        empty_fault=0;error_setg(error,"injected refusal before system realization");return false;
    }
    return __real_sysbus_realize(device,error);
}
void __wrap_qdev_prop_set_string(DeviceState *device,const char *name,const char *value)
{
    if(empty_fault==2 && !strcmp(name,"cpu-type") && object_dynamic_cast(OBJECT(device),TYPE_ARMV7M)) {
        empty_fault=0;value="lqemu-intentionally-unavailable-arm-cpu";
    }
    __real_qdev_prop_set_string(device,name,value);
}
static void *registered_held_reader(void *opaque)
{
    rcu_register_thread();rcu_read_lock();
    CPUState *cpu=first_cpu;g_assert(cpu && cpu->tb_jmp_cache);
    CPUJumpCache *cache=cpu->tb_jmp_cache;
    qemu_sem_post(&reader_ready);qemu_sem_wait(&reader_inspect);
    g_assert(qatomic_read(&observed_free[7])==1 && !qatomic_read(&observed_free[24]));
    g_assert(!strcmp(object_get_typename(OBJECT(cpu)),ARM_CPU_TYPE_NAME("cortex-m4")));
    /* call_rcu writes cache->rcu; inspect guest-cache payload, not its header. */
    g_assert(!cache->array[0].tb && !cache->array[0].code && !cache->array[TB_JMP_CACHE_SIZE-1].tb);
    qemu_sem_post(&reader_checked);qemu_sem_wait(&reader_release);
    rcu_read_unlock();rcu_unregister_thread();return NULL;
}
static void instance_empty_rollbacks(MachineState *machine,const LqCpuHost *host)
{
    CHECK(bql_locked() && !first_cpu && !current_cpu);
    Error *error=NULL;
    for(unsigned stage=1;stage<=4;++stage) {
        LqTcgArmInstance *failed=lq_tcg_arm_instance_new(OBJECT(machine),"core",chip_profile_image,sizeof(chip_profile_image),host,&error);
        CHECK(failed && !error);LqTcgArmCore *failed_core=lq_tcg_arm_instance_core(failed);
        qatomic_set(&watched_free[5],(uintptr_t)failed_core);qatomic_set(&watched_free[6],(uintptr_t)failed);
        empty_fault=stage;
        CHECK(lq_tcg_arm_instance_realize(failed,&error)==-EIO && error && !empty_fault);
        error_free(error);error=NULL;
        CHECK((first_cpu!=NULL)==(stage==4) && lq_tcg_arm_instance_phase(failed)==LQ_ARM_INSTANCE_FAILED);
        ARMv7MState *system=ARMV7M(object_resolve_path_component(OBJECT(failed_core),"system"));
        CHECK((system->cpu!=NULL)==(stage>=3) && (system->nvic.cpu!=NULL)==(stage==4) && !qdev_is_realized(DEVICE(system)));
        CHECK(lq_tcg_arm_core_memory(failed_core)->container==(stage>=2?&system->container:NULL));
        CHECK(lq_tcg_arm_instance_discard_fresh(&failed)==-EBUSY && failed);
        object_ref(OBJECT(failed_core));
        if(stage==4) {
            CPUState *registered=CPU(system->cpu);
            CHECK(first_cpu==registered && !registered->created && registered->tb_jmp_cache);
            CHECK(!registered->as && !registered->cpu_ases && lqemu_vmstate_opaque_entries(registered)==2);
            qatomic_set(&watched_free[7],(uintptr_t)registered);
            qatomic_set(&watched_free[24],(uintptr_t)registered->tb_jmp_cache);
            for(unsigned i=0;i<NUM_GTIMERS;++i) {
                CHECK(system->cpu->gt_timer[i]);
                qatomic_set(&watched_free[19+i],(uintptr_t)system->cpu->gt_timer[i]);
            }
            object_ref(OBJECT(registered));
            CHECK(lq_tcg_arm_instance_rollback_registered(&failed)==-EBUSY && first_cpu==registered);
            CHECK(qatomic_read(&observed_free[7])==1);
            object_unref(OBJECT(registered));
            QemuThread reader;
            qemu_sem_init(&reader_ready,0);qemu_sem_init(&reader_inspect,0);
            qemu_sem_init(&reader_checked,0);qemu_sem_init(&reader_release,0);
            qemu_thread_create(&reader,"registered-reader",registered_held_reader,NULL,QEMU_THREAD_JOINABLE);
            qemu_sem_wait(&reader_ready);
            CHECK(lq_tcg_arm_instance_rollback_registered(&failed)==-EAGAIN && failed);
            CHECK(!first_cpu && qatomic_read(&observed_free[7])==1);
            CHECK(!lqemu_vmstate_opaque_entries(registered) && !registered->tb_jmp_cache);
            for(unsigned i=0;i<NUM_GTIMERS;++i)CHECK(!system->cpu->gt_timer[i] && qatomic_read(&observed_free[19+i])==1);
            printf("ARM registered rollback: retired=1 vmstate=0 cache=0 timersFreed=5 cpuRetained=1\n");
            CHECK(lq_tcg_arm_instance_rollback_registered(&failed)==-EAGAIN && failed);
            qemu_sem_post(&reader_inspect);qemu_sem_wait(&reader_checked);
            CHECK(!qatomic_read(&observed_free[24]));
            qemu_sem_post(&reader_release);bql_unlock();qemu_thread_join(&reader);bql_lock();
            qemu_sem_destroy(&reader_ready);qemu_sem_destroy(&reader_inspect);
            qemu_sem_destroy(&reader_checked);qemu_sem_destroy(&reader_release);
            int status;int64_t deadline=g_get_monotonic_time()+5000000;
            do {
                status=lq_tcg_arm_instance_rollback_registered(&failed);
                if(status!=-EAGAIN)break;
                CHECK(failed && qatomic_read(&observed_free[7])==1);
                CHECK(g_get_monotonic_time()<deadline);bql_unlock();g_usleep(1000);bql_lock();
            } while(true);
            /* Keep the graph alive for the shared pin/reservation checks. */
            CHECK(status==-EBUSY && failed);
        }
        if(stage==3) {
            CPUState *allocated=CPU(system->cpu);
            qatomic_set(&watched_free[7],(uintptr_t)allocated);
            /* Native ARMv7M sets this before entering qdev_realize(CPU).
             * Exercise refusal without entering that irreversible path. */
            system->cpu->env.nvic=&system->nvic;
            CHECK(lq_tcg_arm_instance_rollback_unstarted(&failed)==-ENOTSUP && failed);
            CHECK(!qatomic_read(&observed_free[7]) && system->cpu==ARM_CPU(allocated));
            system->cpu->env.nvic=NULL;
            object_ref(OBJECT(allocated));
            CHECK(lq_tcg_arm_instance_rollback_empty(&failed)==-EBUSY && failed);
            CHECK(lq_tcg_arm_instance_rollback_unstarted(&failed)==-EBUSY && failed);
            CHECK(!qatomic_read(&observed_free[7]) && system->cpu==ARM_CPU(allocated));
            object_unref(OBJECT(allocated));
        }
        CHECK(lq_tcg_arm_instance_rollback_unstarted(&failed)==-EBUSY && failed);
        if(stage==3)CHECK(qatomic_read(&observed_free[7])==1 && !system->cpu);
        CHECK(!OBJECT(system)->parent && !DEVICE(system)->parent_bus);
        CHECK(qatomic_read(&observed_free[5])==stage-1 && qatomic_read(&observed_free[6])==stage-1);
        LqTcgArmInstance *blocked=lq_tcg_arm_instance_new(OBJECT(machine),"blocked",chip_profile_image,sizeof(chip_profile_image),host,&error);
        CHECK(blocked && !error);
        CHECK(lq_tcg_arm_instance_realize(blocked,&error)==-EBUSY && error && !first_cpu);
        error_free(error);error=NULL;
        CHECK(lq_tcg_arm_instance_phase(blocked)==LQ_ARM_INSTANCE_FRESH);
        CHECK(lq_tcg_arm_instance_discard_fresh(&blocked)==0 && !blocked);
        object_unref(OBJECT(failed_core));
        int status;int64_t deadline=g_get_monotonic_time()+5000000;
        do {
            status=lq_tcg_arm_instance_rollback_unstarted(&failed);
            if(!status)break;
            CHECK(status==-EBUSY && failed);CHECK(g_get_monotonic_time()<deadline);
            bql_unlock();g_usleep(1000);bql_lock();
        } while(true);
        CHECK(!failed);
        CHECK(qatomic_read(&observed_free[5])==stage && qatomic_read(&observed_free[6])==stage);
        CHECK(!first_cpu && !object_property_find(OBJECT(machine),"core"));
        CHECK(lq_tcg_arm_instance_rollback_empty(&failed)==0);
        printf("ARM empty rollback: stage=%u cpuCreated=%u pin=refused reservedUntilFree=1 coreFreed=1 instanceFreed=1 nameReleased=1\n",stage,stage>=3);
        if(stage==3)printf("ARM unstarted rollback: cpuFreed=1 cpuPin=refused realizationMarker=refused sameRuntimeRetry=next\n");
        if(stage==4) {
            CHECK(qatomic_read(&observed_free[7])==2 && qatomic_read(&observed_free[24])==1);
            printf("ARM registered rollback: cpuFreed=1 cacheFreed=1 heldReader=1 grace=waited reservation=held sameRuntimeRetry=next\n");
        }
    }
}
