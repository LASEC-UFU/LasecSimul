/* Failed native realization before CPU realization, then same-runtime retry.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "hw/qdev-properties.h"
static unsigned empty_fault;
static bool empty_rollback_mode;
bool __real_sysbus_realize(SysBusDevice *,Error **);
bool __wrap_sysbus_realize(SysBusDevice *,Error **);
void __real_qdev_prop_set_string(DeviceState *,const char *,const char *);
void __wrap_qdev_prop_set_string(DeviceState *,const char *,const char *);
bool __real_object_property_set_bool(Object *,const char *,bool,Error **);
bool __wrap_object_property_set_bool(Object *,const char *,bool,Error **);
bool __wrap_object_property_set_bool(Object *object,const char *name,bool value,Error **error)
{
    if(empty_fault==3 && !strcmp(name,"vfp") && object_dynamic_cast(object,TYPE_ARM_CPU)) {
        empty_fault=0;error_setg(error,"injected CPU property refusal before CPU realization");return false;
    }
    return __real_object_property_set_bool(object,name,value,error);
}
bool __wrap_sysbus_realize(SysBusDevice *device,Error **error)
{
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
static void instance_empty_rollbacks(MachineState *machine,const LqCpuHost *host)
{
    CHECK(bql_locked() && !first_cpu && !current_cpu);
    Error *error=NULL;
    for(unsigned stage=1;stage<=3;++stage) {
        LqTcgArmInstance *failed=lq_tcg_arm_instance_new(OBJECT(machine),"core",chip_profile_image,sizeof(chip_profile_image),host,&error);
        CHECK(failed && !error);LqTcgArmCore *failed_core=lq_tcg_arm_instance_core(failed);
        qatomic_set(&watched_free[5],(uintptr_t)failed_core);qatomic_set(&watched_free[6],(uintptr_t)failed);
        empty_fault=stage;
        CHECK(lq_tcg_arm_instance_realize(failed,&error)==-EIO && error && !empty_fault);
        error_free(error);error=NULL;
        CHECK(!first_cpu && lq_tcg_arm_instance_phase(failed)==LQ_ARM_INSTANCE_FAILED);
        ARMv7MState *system=ARMV7M(object_resolve_path_component(OBJECT(failed_core),"system"));
        CHECK((system->cpu!=NULL)==(stage==3) && !system->nvic.cpu && !qdev_is_realized(DEVICE(system)));
        CHECK(lq_tcg_arm_core_memory(failed_core)->container==(stage>=2?&system->container:NULL));
        CHECK(lq_tcg_arm_instance_discard_fresh(&failed)==-EBUSY && failed);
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
        object_ref(OBJECT(failed_core));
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
        printf("ARM empty rollback: stage=%u cpuCreated=%u pin=refused reservedUntilFree=1 coreFreed=1 instanceFreed=1 nameReleased=1\n",stage,stage==3);
        if(stage==3)printf("ARM unstarted rollback: cpuFreed=1 cpuPin=refused realizationMarker=refused sameRuntimeRetry=next\n");
    }
}
