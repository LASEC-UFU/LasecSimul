/* Unparented lifetime, in-flight free and terminal admission tests.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "runtime_qom_instances.h"
#include "runtime_physmem.h"
static Object *instances_orphan,*instances_static_pin;
static void (*instances_real_free)(void *);
static QemuSemaphore instances_free_entered,instances_free_release;
static QemuThread instances_disposer;
static uintptr_t instances_storage;
static unsigned instances_storage_freed;
static bool instances_static_refused,instances_live_refused,instances_retiring_refused;
static void instances_observe_free(void *pointer)
{
    uintptr_t target=qatomic_read(&instances_storage);
    if(pointer && target==(uintptr_t)pointer && qatomic_cmpxchg(&instances_storage,target,0)==target)qatomic_inc(&instances_storage_freed);
}
static void instances_block_free(void *pointer)
{
    qemu_sem_post(&instances_free_entered);qemu_sem_wait(&instances_free_release);instances_real_free(pointer);
}
static void instances_setup(void)
{
    CHECK(bql_locked());instances_static_pin=lq_tcg_unassigned_region_peek();CHECK(instances_static_pin);object_ref(instances_static_pin);
    instances_orphan=object_new("container");instances_real_free=instances_orphan->free;CHECK(instances_real_free);
    instances_orphan->free=instances_block_free;qatomic_set(&instances_storage,(uintptr_t)instances_orphan);
    qemu_sem_init(&instances_free_entered,0);qemu_sem_init(&instances_free_release,0);
}
static void instances_print(const char *type,const void *identity,void *unused)
{ printf("QOM instance remaining: type=%s identity=%p\n",type,(void *)identity); }
static void instances_refused(void)
{
    LqTcgQomInstances value,saved;memset(&value,0x5a,sizeof(value));memcpy(&saved,&value,sizeof(value));
    CHECK(lq_tcg_seal_qom_instances(&value)==-EBUSY && !memcmp(&value,&saved,sizeof(value)));
}
static void *instances_foreign(void *unused)
{
    LqTcgQomInstances value,saved;memset(&value,0x5a,sizeof(value));memcpy(&saved,&value,sizeof(value));
    bql_lock();CHECK(lq_tcg_seal_qom_instances(&value)==-EPERM && !memcmp(&value,&saved,sizeof(value)));bql_unlock();return NULL;
}
static void *instances_dispose(void *unused){object_unref(instances_orphan);return NULL;}
static void instances_retry(const LqTcgRuntimeRoots *state)
{
    CHECK(bql_locked() && !state->instances.closed);LqTcgQomInstances stats={0};CHECK(!lq_tcg_qom_instances_stats(&stats));
    if(instances_static_pin){
        CHECK(!state->unassigned && stats.live==2 && !stats.retiring && !stats.operations && !stats.closed);
        CHECK(lq_tcg_unassigned_region_peek()==instances_static_pin);object_unref(instances_static_pin);instances_static_pin=NULL;instances_static_refused=true;
    }else if(!instances_live_refused){
        CHECK(state->unassigned==1);CHECK(stats.live==1 && !stats.retiring && !stats.operations && !stats.closed);
        CHECK(!lq_tcg_qom_instances_visit(instances_print,NULL));instances_refused();instances_live_refused=true;
        bql_unlock();QemuThread foreign;qemu_thread_create(&foreign,"qom-instance-foreign",instances_foreign,NULL,QEMU_THREAD_JOINABLE);qemu_thread_join(&foreign);bql_lock();
        qemu_thread_create(&instances_disposer,"qom-instance-dispose",instances_dispose,NULL,QEMU_THREAD_JOINABLE);qemu_sem_wait(&instances_free_entered);
    }else if(!instances_retiring_refused){
        CHECK(!stats.live && stats.retiring==1 && stats.operations==1 && !stats.closed && !instances_storage_freed);
        instances_refused();instances_retiring_refused=true;
        /* Admission stays open after refusal, even while another free is pending. */
        Object *probe=object_new("container");object_unref(probe);
        qemu_sem_post(&instances_free_release);bql_unlock();qemu_thread_join(&instances_disposer);bql_lock();
        instances_orphan=NULL;qemu_sem_destroy(&instances_free_entered);qemu_sem_destroy(&instances_free_release);
        CHECK(instances_storage_freed==1);
    }else{CHECK(false && "unexpected QOM instance blocker after all controlled lifetimes returned");}
}
static void instances_complete(void)
{
    CHECK(instances_static_refused && instances_live_refused && instances_retiring_refused && instances_storage_freed==1);
    CHECK(lq_tcg_unassigned_region_cleared() && !lq_tcg_unassigned_region_peek());
    bql_lock();unsigned sentinel=0;CHECK(!lq_tcg_retire_unassigned_region(&sentinel) && sentinel==1);
    LqTcgQomInstances stats={0},repeat={0};CHECK(!lq_tcg_qom_instances_stats(&stats));
    CHECK(stats.closed && !stats.live && !stats.retiring && !stats.operations && stats.created==stats.disposed && stats.created>0);
    CHECK(!lq_tcg_seal_qom_instances(&repeat) && repeat.closed && repeat.created==stats.created && repeat.disposed==stats.disposed);
    CHECK(!lq_tcg_qom_instances_visit(instances_print,NULL));bql_unlock();
    printf("ARM QOM instances: created=%" PRIu64 " disposed=%" PRIu64 " live=0 retiring=0 operations=0 closed=1 static=cleared orphan=refused finalizing=refused storageFreed=1 foreign=refused repeat=1\n",stats.created,stats.disposed);
    #if LQ_INSTANCES_LATE_NEW
    object_new("container");CHECK(false);
    #endif
    #if LQ_INSTANCES_LATE_INITIALIZE
    Object embedded;object_initialize(&embedded,sizeof(embedded),"container");CHECK(false);
    #endif
}
