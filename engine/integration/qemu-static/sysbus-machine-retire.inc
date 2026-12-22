/* Terminal private machine retirement, composed into native sysbus.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "runtime_machine.h"
#include "runtime_spaces.h"
#include "hw/boards.h"
#include "qemu/accel.h"
#include "sysemu/reset.h"
#include "exec/address-spaces.h"
static bool lq_default_bus_committing,lq_machine_retired;
BusState *lq_tcg_default_bus_peek(void){return main_system_bus;}
bool lq_tcg_retiring_default_bus(BusState *bus)
{
    return bql_locked() && lq_default_bus_committing && bus==main_system_bus &&
        !bus->parent && !bus->num_children && QTAILQ_EMPTY(&bus->children);
}
static int lq_machine_child_count(Object *object,void *opaque)
{ ++*(unsigned *)opaque;return 0; }
static unsigned lq_machine_children(Object *object)
{ unsigned count=0;object_child_foreach(object,lq_machine_child_count,&count);return count; }
int lq_tcg_retire_machine(unsigned *output)
{
    if(!output)return -EINVAL;
    if(!bql_locked())return -EPERM;
    if(!lq_tcg_terminal_runtime_released())return -EBUSY;
    LqTcgMemoryViewStats views={0};int status=lq_tcg_memory_view_stats(&views);
    if(status)return status;
    if(!views.closed || views.live || get_system_memory() || get_system_io())return -EBUSY;
    LqTcgGlobalSpaces spaces={0};status=lq_tcg_retire_global_spaces(&spaces);
    if(status)return status;
    if(lq_machine_retired){*output=6;return 0;}
    MachineState *machine=current_machine;Object *object=OBJECT(machine);
    if(!machine || strcmp(object_get_typename(object),"lqemu-owned-arm-machine") ||
       object->parent!=object_get_root() || qatomic_read(&object->ref)!=2 ||
       !lq_tcg_machine_cache_matches(object) || lq_machine_children(object)!=3)return -EBUSY;
    Object *containers[3];const char *names[]={"peripheral","peripheral-anon","unattached"};
    for(unsigned i=0;i<3;++i){
        containers[i]=object_resolve_path_component(object,names[i]);
        if(!containers[i] || containers[i]->parent!=object ||
           strcmp(object_get_typename(containers[i]),"container") ||
           qatomic_read(&containers[i]->ref)!=1 || lq_machine_children(containers[i])!=(i==2?1:0))return -EBUSY;
    }
    BusState *bus=main_system_bus;AccelState *accel=machine->accelerator;
    if(!bus || OBJECT(bus)->parent!=containers[2] ||
       object_resolve_path_component(containers[2],"sysbus")!=OBJECT(bus) ||
       strcmp(object_get_typename(OBJECT(bus)),"System") || qatomic_read(&OBJECT(bus)->ref)!=2 ||
       bus->parent || bus->num_children || !QTAILQ_EMPTY(&bus->children) || bus->hotplug_handler ||
       bus->reset.count || bus->reset.hold_phase_pending || bus->reset.exit_phase_in_progress ||
       lq_tcg_reset_object_count(OBJECT(bus))!=1 ||
       !accel || strcmp(object_get_typename(OBJECT(accel)),"tcg-accel") ||
       OBJECT(accel)->parent || qatomic_read(&OBJECT(accel)->ref)!=1 || lq_machine_children(OBJECT(accel)))return -EBUSY;
    /* No fallible operation remains after the all-object preflight. The bus
     * has a borrowed reset registration, independent of its QOM references. */
    qemu_unregister_resettable(OBJECT(bus));
    lq_default_bus_committing=true;object_unparent(OBJECT(bus));lq_default_bus_committing=false;
    main_system_bus=NULL;lq_default_bus_terminal=true;object_unref(OBJECT(bus));
    lq_tcg_machine_cache_close(object);current_machine=NULL;
    machine->accelerator=NULL;object_unref(OBJECT(accel));
    object_unparent(object);object_unref(object);
    lq_machine_retired=true;*output=6;return 0;
}
