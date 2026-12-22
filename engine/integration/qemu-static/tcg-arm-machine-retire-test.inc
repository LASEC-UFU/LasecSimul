/* Actual machine/bus/cache/reset retirement, after the owned runtime returns.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "runtime_machine.h"
#include "sysemu/reset.h"
static void *machine_retire_foreign(void *unused)
{
    unsigned count=77;bql_lock();CHECK(lq_tcg_retire_machine(&count)==-EPERM && count==77);bql_unlock();return NULL;
}
static void machine_retirement_complete(void)
{
    unsigned count=77;CHECK(lq_tcg_retire_machine(NULL)==-EINVAL);
    CHECK(lq_tcg_retire_machine(&count)==-EPERM && count==77);
    QemuThread thread;qemu_thread_create(&thread,"machine-foreign",machine_retire_foreign,NULL,QEMU_THREAD_JOINABLE);qemu_thread_join(&thread);
    bql_lock();CHECK(lq_tcg_terminal_runtime_released());
    MachineState *machine=current_machine;BusState *bus=lq_tcg_default_bus_peek();
    Object *objects[6]={OBJECT(machine),object_resolve_path("/machine/peripheral",NULL),
        object_resolve_path("/machine/peripheral-anon",NULL),object_resolve_path("/machine/unattached",NULL),
        OBJECT(bus),OBJECT(machine->accelerator)};
    CHECK(qdev_get_machine()==objects[0] && lq_tcg_machine_cache_matches(objects[0]));
    CHECK(lq_tcg_reset_object_count(OBJECT(bus))==1);
    for(unsigned i=0;i<6;++i){
        CHECK(objects[i]);Object *parent=objects[i]->parent;unsigned refs=qatomic_read(&objects[i]->ref);
        object_ref(objects[i]);CHECK(lq_tcg_retire_machine(&count)==-EBUSY && count==77);
        CHECK(current_machine==machine && lq_tcg_default_bus_peek()==bus && objects[i]->parent==parent && qatomic_read(&objects[i]->ref)==refs+1);
        CHECK(lq_tcg_reset_object_count(OBJECT(bus))==1 && lq_tcg_machine_cache_matches(objects[0]));object_unref(objects[i]);
    }
    for(unsigned i=0;i<4;++i){
        Object *extra=object_new("container");object_property_add_child(objects[i],"terminal-extra",extra);object_unref(extra);
        CHECK(lq_tcg_retire_machine(&count)==-EBUSY && count==77 && current_machine==machine);
        object_unparent(extra);
    }
    qemu_register_resettable(OBJECT(bus));CHECK(lq_tcg_reset_object_count(OBJECT(bus))==2);
    CHECK(lq_tcg_retire_machine(&count)==-EBUSY && count==77);qemu_unregister_resettable(OBJECT(bus));
    CHECK(lq_tcg_reset_object_count(OBJECT(bus))==1);
    bus->reset.count=1;CHECK(lq_tcg_retire_machine(&count)==-EBUSY && count==77);bus->reset.count=0;
    for(unsigned i=0;i<6;++i){qatomic_set(&watched_free[i],(uintptr_t)objects[i]);qatomic_set(&observed_free[i],0);}
    CHECK(lq_tcg_retire_machine(&count)==0 && count==6);
    CHECK(!current_machine && !lq_tcg_default_bus_peek() && !object_resolve_path("/machine",NULL));
    CHECK(lq_tcg_machine_cache_closed());
    /* Compare borrowed pointer identities without dereferencing freed objects. */
    CHECK(lq_tcg_reset_object_count(objects[4])==0);
    for(unsigned i=0;i<6;++i)CHECK(qatomic_read(&observed_free[i])==1);
    CHECK(lq_tcg_retire_machine(&count)==0 && count==6);
    qemu_devices_reset(RESET_TYPE_COLD);
    LqTcgMemoryViewStats views={0};CHECK(!lq_tcg_memory_view_stats(&views) && views.closed && !views.live);
    #if LQ_PROBE_BUS_GETTER
    sysbus_get_default();CHECK(false);
    #endif
    #if LQ_PROBE_CACHE_GETTER
    qdev_get_machine();CHECK(false);
    #endif
    bql_unlock();puts("ARM machine retired: objects=6 machine=1 containers=3 bus=1 accel=1 pins=6 refused children=4 refused reset=detached cache=closed repeat=1");
}
