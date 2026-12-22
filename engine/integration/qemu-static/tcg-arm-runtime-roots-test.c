/* Integrated close: keep real external pins across RCU/IO shutdown retries.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu/thread.h"
#include "runtime_roots.h"
#include "runtime_quiescence.h"
static void roots_test_setup(struct LqTcgArmRuntime *);
static void roots_test_retry(struct LqTcgArmRuntime *,int);
void __wrap_g_free(void *);
void __wrap_qemu_thread_create(QemuThread *,const char *,void *(*)(void *),void *,int);
void *__wrap_qemu_thread_join(QemuThread *);
int roots_baseline_main(int,char **);
#define __wrap_g_free roots_base_g_free
#define __wrap_qemu_thread_create roots_base_thread_create
#define __wrap_qemu_thread_join roots_base_thread_join
#define main roots_baseline_main
#include "tcg-arm-core-test.c"
#undef main
#undef __wrap_g_free
#undef __wrap_qemu_thread_create
#undef __wrap_qemu_thread_join
#include "runtime_machine.h"
#include "runtime_reset.h"
#include "hw/core/resetcontainer.h"
#include "exec/memory-internal.h"
#include "hw/sysbus.h"
static uintptr_t roots_watched[10];
static unsigned roots_frees[10],roots_io_joins,roots_array_releases,roots_pins_returned;
static QemuThread *roots_io;
static GPtrArray *roots_array;
static FlatView *roots_view_pin;
static Object *roots_region_pin,*roots_machine_pin,*roots_reset_pin,*roots_rom_pin;
static bool roots_prepared;
static unsigned roots_shutdown_posts;
#if LQ_QOM_ROOT_RETIRE
#include "tcg-arm-qom-roots-test.inc"
#endif
#if LQ_QOM_INSTANCES
#include "tcg-arm-qom-instances-test.inc"
#endif
#if LQ_QOM_TYPES
#include "tcg-arm-qom-type-inventory-test.inc"
#endif
#if LQ_QOM_PROPERTIES
#include "tcg-arm-qom-properties-test.inc"
#endif
void __wrap_g_free(void *pointer)
{
    #if LQ_QOM_PROPERTIES
    properties_observe_free(pointer);
    #endif
    #if LQ_QOM_ROOT_RETIRE
    qom_observe_free(pointer);
    #endif
    #if LQ_QOM_INSTANCES
    instances_observe_free(pointer);
    #endif
    if(pointer)for(unsigned i=0;i<10;++i){
        uintptr_t watched=qatomic_read(&roots_watched[i]);
        if(watched==(uintptr_t)pointer && qatomic_cmpxchg(&roots_watched[i],watched,0)==watched)qatomic_inc(&roots_frees[i]);
    }
    roots_base_g_free(pointer);
}
void __wrap_qemu_thread_create(QemuThread *thread,const char *name,void *(*entry)(void *),void *arg,int mode)
{
    if(!strcmp(name,"lqemu-owned-io"))roots_io=thread;
    roots_base_thread_create(thread,name,entry,arg,mode);
}
void *__wrap_qemu_thread_join(QemuThread *thread)
{
    void *result=roots_base_thread_join(thread);if(thread==roots_io)++roots_io_joins;return result;
}
gpointer *__real_g_ptr_array_free(GPtrArray *,gboolean);
gpointer *__wrap_g_ptr_array_free(GPtrArray *,gboolean);
gpointer *__wrap_g_ptr_array_free(GPtrArray *array,gboolean segment)
{
    if(array==roots_array){CHECK(segment);roots_array=NULL;++roots_array_releases;}
    return __real_g_ptr_array_free(array,segment);
}
static void roots_test_setup(LqTcgArmRuntime *runtime)
{
    CHECK(!roots_prepared);bql_lock();roots_prepared=true;
    #if LQ_QOM_ROOT_RETIRE
    qom_test_setup();
    #endif
    #if LQ_QOM_INSTANCES
    instances_setup();
    #if LQ_QOM_TYPES
    types_setup();
    #if LQ_QOM_PROPERTIES
    properties_setup();
    #endif
    #endif
    #endif
    Object *machine=OBJECT(current_machine);
    Object *objects[10]={OBJECT(get_system_memory()),OBJECT(get_system_io()),machine,
        object_resolve_path("/machine/peripheral",NULL),object_resolve_path("/machine/peripheral-anon",NULL),
        object_resolve_path("/machine/unattached",NULL),OBJECT(lq_tcg_default_bus_peek()),
        OBJECT(current_machine->accelerator),lq_tcg_reset_root_peek(),lq_tcg_rom_reset_object()};
    for(unsigned i=0;i<10;++i){CHECK(objects[i]);qatomic_set(&roots_watched[i],(uintptr_t)objects[i]);}
    roots_view_pin=address_space_to_flatview(&address_space_io);qatomic_inc(&roots_view_pin->ref);
    roots_region_pin=objects[0];roots_machine_pin=objects[2];roots_reset_pin=objects[8];roots_rom_pin=objects[9];
    object_ref(roots_region_pin);object_ref(roots_machine_pin);object_ref(roots_reset_pin);object_ref(roots_rom_pin);
    LqTcgResetContainerView view={0};lq_tcg_reset_container_view(RESETTABLE_CONTAINER(objects[8]),&view);roots_array=view.array;
    LqTcgRuntimeRoots state={0};CHECK(!lq_tcg_arm_runtime_roots_progress(runtime,&state));
    CHECK(!state.spaces.spaces && !state.shutdown_posts && !state.io_joined);bql_unlock();
}
static void roots_test_retry(LqTcgArmRuntime *runtime,int status)
{
    if(!runtime || !roots_prepared)return;
    CHECK(status==-EAGAIN || status==-EBUSY);bql_lock();LqTcgRuntimeRoots state={0};
    CHECK(!lq_tcg_arm_runtime_roots_progress(runtime,&state));
    if(state.shutdown_complete){CHECK(state.io_joined && roots_io_joins==1 && state.shutdown_posts==1);roots_shutdown_posts=state.shutdown_posts;}
    if(status==-EBUSY && !state.spaces.spaces && !first_cpu && !lq_tcg_runtime_live_graphs() && roots_view_pin){
        if(lq_tcg_empty_io_cleanup_complete() && !lq_tcg_rcu_retirement_open()){
            flatview_unref(roots_view_pin);roots_view_pin=NULL;++roots_pins_returned;
            LqTcgGlobalSpaces value,saved;memset(&value,0x5a,sizeof(value));memcpy(&saved,&value,sizeof(value));
            CHECK(lq_tcg_retire_global_spaces(&value)==-EBUSY && !memcmp(&value,&saved,sizeof(value)));
            puts("ARM roots guard: emptyIo=complete rcu=closed spaces=refused output=unchanged");
        }
        CHECK(lq_tcg_rcu_retirement_open());CHECK(!lq_tcg_runtime_closing() || lq_tcg_empty_io_cleanup_complete());
        if(roots_view_pin){flatview_unref(roots_view_pin);roots_view_pin=NULL;++roots_pins_returned;}
    }else if(status==-EBUSY && state.io_joined && !state.regions && roots_region_pin){
        CHECK(!roots_frees[0] && !roots_frees[1] && current_machine);
        object_unref(roots_region_pin);roots_region_pin=NULL;++roots_pins_returned;
    }else if(status==-EBUSY && state.regions==2 && !state.machine && roots_machine_pin){
        CHECK(!get_system_memory() && !get_system_io() && current_machine && !roots_frees[2]);
        object_unref(roots_machine_pin);roots_machine_pin=NULL;++roots_pins_returned;
    }else if(status==-EBUSY && state.machine==6 && !state.reset && roots_reset_pin){
        CHECK(!current_machine && lq_tcg_reset_root_peek() && !roots_frees[8]);
        object_unref(roots_reset_pin);roots_reset_pin=NULL;++roots_pins_returned;
    }else if(status==-EBUSY && state.machine==6 && !state.reset && roots_rom_pin){
        CHECK(!roots_frees[9] && lq_tcg_reset_root_peek());
        object_unref(roots_rom_pin);roots_rom_pin=NULL;++roots_pins_returned;
    }
    #if LQ_QOM_ROOT_RETIRE
    else if(status==-EBUSY && state.reset==2 && !state.qom.closed){qom_test_retry(&state);}
    #endif
    #if LQ_QOM_INSTANCES
    else if(status==-EBUSY && state.qom.closed && !state.instances.closed){instances_retry(&state);}
    #endif
    #if LQ_QOM_PROPERTIES
    else if(status==-EBUSY && state.instances.closed && !state.types.properties_closed){properties_retry(&state);}
    #endif
    bql_unlock();
}
int main(int argc,char **argv)
{
    #if LQ_ROOTS_CALLER_FIBER
    CHECK(!IsThreadAFiber() && ConvertThreadToFiberEx(NULL,FIBER_FLAG_FLOAT_SWITCH));
    #endif
    int status=roots_baseline_main(argc,argv);if(status)return status;
    const char *failure=getenv("LASECSIMUL_LQEMU_RUNTIME_FAILURE");
    CHECK(!current_machine && !get_system_memory() && !get_system_io() && lq_tcg_reset_root_closed());
    CHECK(roots_prepared && roots_pins_returned==5 && roots_shutdown_posts==1 && roots_io_joins==1 && roots_array_releases==1);
    for(unsigned i=0;i<10;++i)CHECK(qatomic_read(&roots_frees[i])==1);
    bql_lock();LqTcgMemoryViewStats views={0};CHECK(!lq_tcg_memory_view_stats(&views) && views.closed && !views.live && views.created==views.disposed && views.created>0);bql_unlock();
    printf("ARM integrated roots: frees=10 pinsReturned=5 shutdownPosts=1 ioJoins=1 array=1 handleCleared=1 views=closed created=%u disposed=%u callerFiber=%d\n",views.created,views.disposed,LQ_ROOTS_CALLER_FIBER);

    if(failure && strcmp(failure,"0"))printf("ARM integrated roots: failedBootstrap=%s globalsRetired=1 frees=10 pinsReturned=5 ioJoins=1\n",failure);
    #if LQ_QOM_ROOT_RETIRE
    qom_test_complete();
    #endif
    #if LQ_QOM_INSTANCES
    instances_complete();
    #if LQ_QOM_TYPES
    #if LQ_QOM_PROPERTIES
    properties_complete();
    #else
    types_complete();
    #endif
    #endif
    #endif
    #if LQ_ROOTS_CALLER_FIBER
    CHECK(IsThreadAFiber() && ConvertFiberToThread());
    #else
    CHECK(!IsThreadAFiber());
    #endif
    return 0;
}
