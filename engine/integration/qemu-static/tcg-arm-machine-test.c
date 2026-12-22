/* Global machine roots after the genuine owned runtime stops.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "runtime_spaces.h"
#if LQ_MACHINE_RETIRE
#include "runtime_machine.h"
#if LQ_RESET_ROOT_RETIRE
#include "runtime_reset.h"
#endif
#endif
#if LQ_SPACE_RETIRE
static void machine_spaces_live(void);
void machine_space_before(void);
void machine_space_after(int,const LqTcgGlobalSpaces *);
#endif
int machine_baseline_main(int argc,char **argv);
#define main machine_baseline_main
#include "tcg-arm-core-test.c"
#undef main
#include "qemu/accel.h"
#include "hw/sysbus.h"
#include "qom/object.h"
#if LQ_SPACE_RETIRE
static bool spaces_prepared,spaces_reader_released,spaces_late_released,spaces_history_released;
static QemuThread spaces_reader;
static QemuSemaphore spaces_ready,spaces_release;
static FlatView *spaces_empty,*spaces_io,*spaces_late_pin,*spaces_history_late;
static LqTcgGlobalSpaces spaces_progress;
static void machine_spaces_live(void){
    LqTcgGlobalSpaces value,saved;memset(&value,0x5a,sizeof(value));memcpy(&saved,&value,sizeof(value));
    #if LQ_RESET_ROOT_RETIRE
    unsigned reset_roots=77;bql_lock();CHECK(lq_tcg_retire_reset_root(&reset_roots)==-EBUSY && reset_roots==77);bql_unlock();
    #endif
    #if LQ_MACHINE_RETIRE
    unsigned machines=77;bql_lock();CHECK(lq_tcg_retire_machine(&machines)==-EBUSY && machines==77);bql_unlock();
    #endif
    #if LQ_REGION_RETIRE
    unsigned count=77;bql_lock();CHECK(lq_tcg_retire_global_regions(&count)==-EBUSY && count==77);bql_unlock();
    #endif
    bql_lock();CHECK(lq_tcg_retire_global_spaces(&value)==-EBUSY && !memcmp(&value,&saved,sizeof(value)));bql_unlock();
}
static void *machine_spaces_foreign(void *unused){
    LqTcgGlobalSpaces value,saved;memset(&value,0x5a,sizeof(value));memcpy(&saved,&value,sizeof(value));
    bql_lock();CHECK(lq_tcg_retire_global_spaces(&value)==-EPERM && !memcmp(&value,&saved,sizeof(value)));bql_unlock();return NULL;
}
static void *machine_spaces_reader(void *unused){
    rcu_register_thread();rcu_read_lock();
    FlatView *view=address_space_to_flatview(&address_space_io);CHECK(view==spaces_io && view->nr==1);
    qemu_sem_post(&spaces_ready);qemu_sem_wait(&spaces_release);
    CHECK(view->root==get_system_io() && view->nr==1 && !qatomic_read(&observed_free[12]));
    qatomic_inc(&view->ref);spaces_history_late=view;
    rcu_read_unlock();rcu_unregister_thread();return NULL;
}
void machine_space_before(void){
    if(spaces_prepared)return;
    spaces_prepared=true;
    CHECK(bql_locked() && !lq_tcg_runtime_closing());
    LqTcgGlobalSpaces value,saved;memset(&value,0x5a,sizeof(value));memcpy(&saved,&value,sizeof(value));
    bql_unlock();CHECK(lq_tcg_retire_global_spaces(&value)==-EPERM && !memcmp(&value,&saved,sizeof(value)));bql_lock();
    CHECK(lq_tcg_retire_global_spaces(NULL)==-EINVAL);
    spaces_empty=address_space_to_flatview(&address_space_memory);spaces_io=address_space_to_flatview(&address_space_io);
    qatomic_inc(&spaces_io->ref);
    CHECK(lq_tcg_retire_global_spaces(&value)==-EBUSY && !memcmp(&value,&saved,sizeof(value)));
    CHECK(!lq_tcg_runtime_closing() && address_space_io.root==get_system_io());flatview_unref(spaces_io);
    MemoryListener pin={.name="global-space-pin"};memory_listener_register(&pin,&address_space_memory);
    CHECK(lq_tcg_retire_global_spaces(&value)==-EBUSY && !memcmp(&value,&saved,sizeof(value)));
    CHECK(!lq_tcg_runtime_closing());memory_listener_unregister(&pin);
    /* Retain a view which is no longer current or cached. */
    FlatView *history=address_space_to_flatview(&address_space_io);qatomic_inc(&history->ref);
    memory_region_set_enabled(get_system_io(),false);memory_region_set_enabled(get_system_io(),true);
    CHECK(address_space_to_flatview(&address_space_io)!=history);
    int history_status=lq_tcg_retire_global_spaces(&value);
    CHECK(history_status==-EBUSY && !memcmp(&value,&saved,sizeof(value)) && !lq_tcg_runtime_closing());
    flatview_unref(history);
    int64_t until=g_get_monotonic_time()+5000000;
    for(;;){LqTcgMemoryViewStats stats={0};CHECK(lq_tcg_memory_view_stats(&stats)==0);
        if(stats.live==2)break;
        CHECK(g_get_monotonic_time()<until);bql_unlock();g_usleep(1000);bql_lock();
    }
    spaces_empty=address_space_to_flatview(&address_space_memory);spaces_io=address_space_to_flatview(&address_space_io);
    qatomic_set(&watched_free[10],(uintptr_t)address_space_memory.name);qatomic_set(&observed_free[10],0);
    qatomic_set(&watched_free[11],(uintptr_t)address_space_io.name);qatomic_set(&observed_free[11],0);
    qatomic_set(&watched_free[12],(uintptr_t)spaces_io);qatomic_set(&observed_free[12],0);
    qatomic_set(&watched_free[13],(uintptr_t)spaces_empty);qatomic_set(&observed_free[13],0);
    qemu_sem_init(&spaces_ready,0);qemu_sem_init(&spaces_release,0);
    qemu_thread_create(&spaces_reader,"global-spaces-reader",machine_spaces_reader,NULL,QEMU_THREAD_JOINABLE);qemu_sem_wait(&spaces_ready);
}
void machine_space_after(int status,const LqTcgGlobalSpaces *value){
    spaces_progress=*value;
    if(!spaces_reader_released){
        CHECK(status==-EAGAIN && value->spaces==2 && !value->spaces_grace_complete && lq_tcg_runtime_closing());
        for(unsigned i=10;i<=13;++i)CHECK(!qatomic_read(&observed_free[i]));
        QemuThread foreign;qemu_thread_create(&foreign,"spaces-foreign",machine_spaces_foreign,NULL,QEMU_THREAD_JOINABLE);qemu_thread_join(&foreign);
        qatomic_inc(&spaces_empty->ref);spaces_late_pin=spaces_empty;
        qemu_sem_post(&spaces_release);qemu_thread_join(&spaces_reader);spaces_reader_released=true;
        qemu_sem_destroy(&spaces_ready);qemu_sem_destroy(&spaces_release);
    }else if(status==-EBUSY && value->spaces_grace_complete && !spaces_late_released){
        CHECK(!value->cache_released && !qatomic_read(&observed_free[13]));
        flatview_unref(spaces_late_pin);spaces_late_pin=NULL;spaces_late_released=true;
    }else if(status==-EBUSY && value->spaces_grace_complete && !spaces_history_released){
        CHECK(!value->cache_released && !qatomic_read(&observed_free[12]));
        CHECK(spaces_history_late);flatview_unref(spaces_history_late);spaces_history_late=NULL;spaces_history_released=true;
    }else if(status==-EBUSY){CHECK(!value->cache_released || !spaces_history_released);}

}
static void machine_spaces_complete(void){
    CHECK(spaces_reader_released && spaces_late_released && spaces_history_released && spaces_progress.spaces==2 && spaces_progress.spaces_grace_complete && spaces_progress.cache_released && spaces_progress.views_grace_complete);
    CHECK(!address_space_memory.root && !address_space_memory.current_map && !address_space_memory.name);
    CHECK(!address_space_io.root && !address_space_io.current_map && !address_space_io.name);
    for(unsigned i=10;i<=13;++i)CHECK(qatomic_read(&observed_free[i])==1);
    LqTcgGlobalSpaces repeated={0};bql_lock();CHECK(lq_tcg_retire_global_spaces(&repeated)==0 && repeated.spaces==2 && repeated.spaces_grace_complete && repeated.cache_released && repeated.views_grace_complete);bql_unlock();
    LqTcgMemoryViewStats stats={0};bql_lock();CHECK(lq_tcg_memory_view_stats(&stats)==0 && !stats.live && stats.closed && stats.created==stats.disposed && stats.created>2);bql_unlock();
    printf("ARM tracked views: created=%u disposed=%u live=0 closed=1 historical=refused lateHistorical=retained\n",stats.created,stats.disposed);
    puts("ARM global spaces: spaces=2 watchedViews=2 names=2 active=refused listener=refused pin=refused latePin=retained reader=RCU cache=freed repeat=1");
}
#endif
#if LQ_REGION_RETIRE
static void *regions_foreign(void *unused){
    unsigned count=77;bql_lock();CHECK(lq_tcg_retire_global_regions(&count)==-EPERM && count==77);bql_unlock();return NULL;
}
static void machine_regions_complete(void){
    unsigned count=77;CHECK(lq_tcg_retire_global_regions(NULL)==-EINVAL);
    CHECK(lq_tcg_retire_global_regions(&count)==-EPERM && count==77);
    QemuThread thread;qemu_thread_create(&thread,"regions-foreign",regions_foreign,NULL,QEMU_THREAD_JOINABLE);qemu_thread_join(&thread);
    bql_lock();MemoryRegion *regions[2]={get_system_memory(),get_system_io()};
    for(unsigned i=0;i<2;++i){
        Object *parent=OBJECT(regions[i])->parent;object_ref(OBJECT(regions[i]));
        CHECK(lq_tcg_retire_global_regions(&count)==-EBUSY && count==77);
        CHECK(get_system_memory()==regions[0] && get_system_io()==regions[1]);
        CHECK(OBJECT(regions[i])->parent==parent && qatomic_read(&OBJECT(regions[i])->ref)==2);
        object_unref(OBJECT(regions[i]));
        qatomic_set(&watched_free[14+i],(uintptr_t)regions[i]);qatomic_set(&observed_free[14+i],0);
    }
    CHECK(lq_tcg_retire_global_regions(&count)==0 && count==2);
    CHECK(!get_system_memory() && !get_system_io());
    CHECK(qatomic_read(&observed_free[14])==1 && qatomic_read(&observed_free[15])==1);
    CHECK(lq_tcg_retire_global_regions(&count)==0 && count==2);
    LqTcgMemoryViewStats stats={0};CHECK(!lq_tcg_memory_view_stats(&stats) && stats.closed && !stats.live && stats.created==stats.disposed);
    bql_unlock();puts("ARM global regions: freed=2 globals=null pin=refused owner=checked repeat=1 views=closed");
}
#endif
#if LQ_MACHINE_RETIRE
#include "tcg-arm-machine-retire-test.inc"
#if LQ_RESET_ROOT_RETIRE
#include "tcg-arm-reset-root-test.inc"
#endif
#endif
static int machine_tree(Object *object,void *opaque){
    unsigned depth=*(unsigned *)opaque;
    printf("MACHINE_NODE depth=%u type=%s refs=%d\n",depth,object_get_typename(object),qatomic_load_acquire(&object->ref));
    unsigned child_depth=depth+1;object_child_foreach(object,machine_tree,&child_depth);return 0;
}
int main(int argc,char **argv){
    int status=machine_baseline_main(argc,argv);if(status)return status;
    #if LQ_SPACE_RETIRE
    machine_spaces_complete();
    #endif
    #if LQ_REGION_RETIRE
    #if LQ_RESET_ROOT_RETIRE
    unsigned reset_roots=77;bql_lock();CHECK(lq_tcg_retire_reset_root(&reset_roots)==-EBUSY && reset_roots==77);bql_unlock();
    #endif
    #if LQ_MACHINE_RETIRE
    unsigned machines=77;bql_lock();CHECK(lq_tcg_retire_machine(&machines)==-EBUSY && machines==77);bql_unlock();
    #endif
    machine_regions_complete();
    #endif
    bql_lock();CHECK(!current_cpu && !first_cpu && lq_tcg_runtime_closing() && !lq_tcg_runtime_live_graphs());
    CHECK(current_machine);unsigned depth=0;machine_tree(OBJECT(current_machine),&depth);
    AccelState *acc=current_machine->accelerator;CHECK(acc);
    printf("MACHINE_ACCEL type=%s refs=%d\n",object_get_typename(OBJECT(acc)),qatomic_load_acquire(&OBJECT(acc)->ref));
    printf("MACHINE_BUS refs=%d children=%u\n",qatomic_load_acquire(&OBJECT(sysbus_get_default())->ref),sysbus_get_default()->num_children);
    if(address_space_memory.current_map)printf("MACHINE_AS memoryRefs=%d ioRefs=%d memoryListeners=%d ioListeners=%d memoryEvents=%u ioEvents=%u memoryClients=%d ioClients=%d\n",
        qatomic_read(&address_space_to_flatview(&address_space_memory)->ref),qatomic_read(&address_space_to_flatview(&address_space_io)->ref),
        !QTAILQ_EMPTY(&address_space_memory.listeners),!QTAILQ_EMPTY(&address_space_io.listeners),address_space_memory.ioeventfd_nb,address_space_io.ioeventfd_nb,
        !QLIST_EMPTY(&address_space_memory.map_client_list),!QLIST_EMPTY(&address_space_io.map_client_list));
    bql_unlock();
    #if LQ_MACHINE_RETIRE
    machine_retirement_complete();
    #if LQ_RESET_ROOT_RETIRE
    reset_root_complete();
    #endif
    #else
    puts("ARM machine roots: observed=1 runtimeStopped=1 release=not-attempted");
    #endif
    return 0;
}
