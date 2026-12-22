/* Central QOM instance lifetimes, including unparented and embedded storage.
 * Included after native QOM headers, before the implementation.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/main-loop.h"
#include "runtime_qom_instances.h"
#include "runtime_qom.h"
#include "runtime_spaces.h"
#include "runtime_machine.h"
#define LQ_QOM_REGISTRY_CLOSED (UINT64_C(1)<<63)
typedef struct LqQomInstance { Object *identity;const char *type; } LqQomInstance;
static GMutex lq_qom_instances_lock;
static GHashTable *lq_qom_instances;
static uint64_t lq_qom_instance_operations;
static bool lq_qom_instances_sealed;
static LqTcgQomInstances lq_qom_instance_counts;
static bool lq_qom_registry_try_enter(void)
{
    uint64_t state=qatomic_load_acquire(&lq_qom_instance_operations);
    do {
        if((state&LQ_QOM_REGISTRY_CLOSED) || state==LQ_QOM_REGISTRY_CLOSED-1)return false;
        uint64_t previous=qatomic_cmpxchg(&lq_qom_instance_operations,state,state+1);
        if(previous==state)return true;
        state=previous;
    }while(true);
}
static void lq_qom_registry_enter(void)
{
    if(!lq_qom_registry_try_enter())g_error("QOM instance operation after terminal registry close");
}
static void lq_qom_registry_leave(void)
{ qatomic_fetch_sub(&lq_qom_instance_operations,1); }
static void lq_qom_instance_created(Object *object,const char *type)
{
    LqQomInstance *node=g_new(LqQomInstance,1);*node=(LqQomInstance){object,type};
    g_mutex_lock(&lq_qom_instances_lock);
    if(!lq_qom_instances)lq_qom_instances=g_hash_table_new(g_direct_hash,g_direct_equal);
    if(g_hash_table_contains(lq_qom_instances,object))g_error("Duplicate QOM instance initialization");
    g_hash_table_insert(lq_qom_instances,object,node);
    ++lq_qom_instance_counts.live;++lq_qom_instance_counts.created;
    g_mutex_unlock(&lq_qom_instances_lock);
}
static LqQomInstance *lq_qom_instance_retiring(Object *object)
{
    g_mutex_lock(&lq_qom_instances_lock);LqQomInstance *node=g_hash_table_lookup(lq_qom_instances,object);
    if(!node || !lq_qom_instance_counts.live)g_error("Untracked QOM instance finalization");
    g_hash_table_remove(lq_qom_instances,object);
    --lq_qom_instance_counts.live;++lq_qom_instance_counts.retiring;
    g_mutex_unlock(&lq_qom_instances_lock);return node;
}
static void lq_qom_instance_disposed(LqQomInstance *node)
{
    g_mutex_lock(&lq_qom_instances_lock);
    if(!lq_qom_instance_counts.retiring)g_error("Unbalanced QOM finalization receipt");
    --lq_qom_instance_counts.retiring;++lq_qom_instance_counts.disposed;
    g_mutex_unlock(&lq_qom_instances_lock);g_free(node);
}
int lq_tcg_qom_instances_stats(LqTcgQomInstances *output)
{
    if(!output)return -EINVAL;
    if(!bql_locked())return -EPERM;
    if(!lq_qom_registry_try_enter()){
        if(!qatomic_load_acquire(&lq_qom_instances_sealed))return -EAGAIN;
        *output=lq_qom_instance_counts;return 0;
    }
    g_mutex_lock(&lq_qom_instances_lock);*output=lq_qom_instance_counts;output->operations=qatomic_load_acquire(&lq_qom_instance_operations)-1;g_mutex_unlock(&lq_qom_instances_lock);
    lq_qom_registry_leave();return 0;
}
int lq_tcg_qom_instances_visit(void (*visit)(const char *,const void *,void *),void *opaque)
{
    if(!visit)return -EINVAL;
    if(!bql_locked())return -EPERM;
    if(!lq_qom_registry_try_enter())return qatomic_load_acquire(&lq_qom_instances_sealed)?0:-EAGAIN;
    GArray *snapshot=g_array_new(false,false,sizeof(LqQomInstance));
    g_mutex_lock(&lq_qom_instances_lock);
    if(lq_qom_instances){GHashTableIter iter;LqQomInstance *node;g_hash_table_iter_init(&iter,lq_qom_instances);
        while(g_hash_table_iter_next(&iter,NULL,(gpointer *)&node))g_array_append_val(snapshot,*node);}
    g_mutex_unlock(&lq_qom_instances_lock);
    for(unsigned i=0;i<snapshot->len;++i){LqQomInstance *node=&g_array_index(snapshot,LqQomInstance,i);visit(node->type,node->identity,opaque);}
    g_array_free(snapshot,true);lq_qom_registry_leave();return 0;
}
int lq_tcg_seal_qom_instances(LqTcgQomInstances *output)
{
    if(!output)return -EINVAL;
    if(!bql_locked())return -EPERM;
    if(!lq_tcg_terminal_runtime_released() || !lq_tcg_qom_roots_closed())return -EBUSY;
    LqTcgGlobalSpaces spaces={0};int status=lq_tcg_retire_global_spaces(&spaces);if(status)return status;
    if(!lq_qom_registry_try_enter()){
        if(!qatomic_load_acquire(&lq_qom_instances_sealed))return -EAGAIN;
        *output=lq_qom_instance_counts;return 0;
    }
    g_mutex_lock(&lq_qom_instances_lock);
    if(lq_qom_instance_counts.live || lq_qom_instance_counts.retiring ||
       lq_qom_instance_counts.created!=lq_qom_instance_counts.disposed ||
       qatomic_cmpxchg(&lq_qom_instance_operations,1,LQ_QOM_REGISTRY_CLOSED)!=1){
        g_mutex_unlock(&lq_qom_instances_lock);lq_qom_registry_leave();return -EBUSY;
    }
    GHashTable *table=lq_qom_instances;lq_qom_instances=NULL;
    lq_qom_instance_counts.closed=true;
    g_mutex_unlock(&lq_qom_instances_lock);if(table)g_hash_table_unref(table);g_mutex_clear(&lq_qom_instances_lock);
    qatomic_store_release(&lq_qom_instances_sealed,true);*output=lq_qom_instance_counts;return 0;
}
