/* Pure-container root ownership, deep trees and atomic refusal.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "runtime_qom.h"
static uintptr_t qom_watched[1024];
static unsigned qom_frees[1024],qom_count,qom_pins_returned;
static Object *qom_public,*qom_internal,*qom_pins[3],*qom_unknown;
static bool qom_collected,qom_unknown_refused,qom_property_refused;
static bool qom_property(Object *object,Error **error){return true;}
static void qom_observe_free(void *pointer)
{
    if(pointer)for(unsigned i=0;i<qatomic_read(&qom_count);++i){
        uintptr_t target=qatomic_read(&qom_watched[i]);
        if(target==(uintptr_t)pointer && qatomic_cmpxchg(&qom_watched[i],target,0)==target)qatomic_inc(&qom_frees[i]);
    }
}
static int qom_collect_watch(Object *object,void *unused)
{
    if(strcmp(object_get_typename(object),"container"))return 0;
    unsigned i=qatomic_read(&qom_count);CHECK(i<G_N_ELEMENTS(qom_watched));
    qatomic_set(&qom_watched[i],(uintptr_t)object);qatomic_set(&qom_count,i+1);
    object_child_foreach(object,qom_collect_watch,NULL);return 0;
}
static void *qom_foreign(void *unused)
{
    LqTcgQomRoots value,saved;memset(&value,0x5a,sizeof(value));memcpy(&saved,&value,sizeof(value));
    bql_lock();CHECK(lq_tcg_retire_qom_roots(&value)==-EPERM && !memcmp(&value,&saved,sizeof(value)));bql_unlock();return NULL;
}
static void qom_test_setup(void)
{
    CHECK(bql_locked());LqTcgQomRoots value,saved;memset(&value,0x5a,sizeof(value));memcpy(&saved,&value,sizeof(value));
    CHECK(lq_tcg_retire_qom_roots(&value)==-EBUSY && !memcmp(&value,&saved,sizeof(value)));
    qom_public=object_get_root();
    #if LQ_QOM_NATIVE_TREE
    CHECK(!lq_tcg_qom_root_peek(true));Object *base=qom_public;
    #elif LQ_QOM_PUBLIC_ONLY
    CHECK(!lq_tcg_qom_root_peek(true));Object *base=container_get(qom_public,"/terminal-tree");
    #else
    qom_internal=object_get_internal_root();Object *base=qom_internal;
    #endif
    Object *leaf=base;
    #if !LQ_QOM_NATIVE_TREE
    for(unsigned i=0;i<128;++i){
        Object *child=object_new("container");object_property_add_child(leaf,"terminal-layer",child);object_unref(child);leaf=child;
    }
    #endif
    qom_pins[0]=qom_public;qom_pins[1]=base;qom_pins[2]=leaf;
    for(unsigned i=0;i<3;++i)object_ref(qom_pins[i]);

}
static void qom_test_retry(const LqTcgRuntimeRoots *state)
{
    CHECK(bql_locked() && !state->qom.closed && !state->qom.objects && !state->qom.roots);
    CHECK(lq_tcg_qom_root_peek(false)==qom_public && lq_tcg_qom_root_peek(true)==qom_internal);
    if(!qom_collected){
        qom_collected=true;qom_collect_watch(qom_public,NULL);if(qom_internal)qom_collect_watch(qom_internal,NULL);
        CHECK(LQ_QOM_NATIVE_TREE?qom_count==1:qom_count>128);
        bql_unlock();QemuThread thread;qemu_thread_create(&thread,"qom-root-foreign",qom_foreign,NULL,QEMU_THREAD_JOINABLE);qemu_thread_join(&thread);bql_lock();
    }
    for(unsigned i=0;i<qom_count;++i)CHECK(!qatomic_read(&qom_frees[i]));
    if(qom_pins_returned<3){
        object_unref(qom_pins[qom_pins_returned]);qom_pins[qom_pins_returned]=NULL;++qom_pins_returned;
        if(qom_pins_returned==3){
            qom_unknown=object_new("resettable-container");object_property_add_child(qom_public,"terminal-noncontainer",qom_unknown);object_unref(qom_unknown);
        }
    }else if(!qom_unknown_refused){
        CHECK(qom_unknown && qom_unknown->parent==qom_public);
        qom_unknown_refused=true;object_unparent(qom_unknown);qom_unknown=NULL;
        object_property_add_bool(qom_public,"terminal-property",qom_property,NULL);
    }else if(!qom_property_refused){
        qom_property_refused=true;object_property_del(qom_public,"terminal-property");
    }else{
        CHECK(false && "unexpected QOM root refusal after returning every pin and probe");
    }
}
static void qom_test_complete(void)
{
    CHECK(lq_tcg_qom_roots_closed());CHECK(!lq_tcg_qom_root_peek(false) && !lq_tcg_qom_root_peek(true));
    CHECK(qom_pins_returned==3 && qom_unknown_refused && qom_property_refused);
    for(unsigned i=0;i<qom_count;++i)CHECK(qatomic_read(&qom_frees[i])==1);
    bql_lock();LqTcgQomRoots value={0};CHECK(!lq_tcg_retire_qom_roots(&value) && value.closed && value.objects==qom_count && value.roots==(LQ_QOM_PUBLIC_ONLY?1:2));bql_unlock();
    printf("ARM QOM roots: roots=%u objects=%u frees=%u pins=3 refused unknown=refused property=refused depth=%u caches=null repeat=1\n",value.roots,value.objects,qom_count,(unsigned)(LQ_QOM_NATIVE_TREE?0:128));
    #if LQ_QOM_PROBE_PUBLIC
    object_get_root();CHECK(false);
    #endif
    #if LQ_QOM_PROBE_INTERNAL
    object_get_internal_root();CHECK(false);
    #endif
}
