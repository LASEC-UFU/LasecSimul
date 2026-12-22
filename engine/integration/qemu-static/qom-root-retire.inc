/* Composed into native QOM; inspect exact child ownership and callbacks.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/main-loop.h"
#include "runtime_qom.h"
#include "runtime_spaces.h"
#include "runtime_machine.h"
#include "runtime_reset.h"
static LqTcgQomRoots lq_qom_root_progress;
static bool lq_qom_collect(GPtrArray *nodes,GHashTable *seen,Object *root)
{
    if(root->parent || !g_hash_table_add(seen,root))return false;
    g_ptr_array_add(nodes,root);return true;
}
static bool lq_qom_container_tree(GPtrArray *nodes,GHashTable *seen)
{
    for(unsigned i=0;i<nodes->len;++i){
        Object *object=g_ptr_array_index(nodes,i);
        if(strcmp(object_get_typename(object),"container") ||
           qatomic_read(&object->ref)!=1 || object->free!=g_free || object->class->unparent)return false;
        GHashTableIter iter;ObjectProperty *property;
        g_hash_table_iter_init(&iter,object->properties);
        while(g_hash_table_iter_next(&iter,NULL,(gpointer *)&property)){
            if(strcmp(property->type,"child<container>") || property->get!=object_get_child_property ||
               property->set || property->release!=object_finalize_child_property ||
               property->resolve!=object_resolve_child_property)return false;
            Object *child=property->opaque;
            if(!child || child->parent!=object || !g_hash_table_add(seen,child))return false;
            g_ptr_array_add(nodes,child);
        }
    }
    return true;
}
int lq_tcg_retire_qom_roots(LqTcgQomRoots *output)
{
    if(!output)return -EINVAL;
    if(!bql_locked())return -EPERM;
    if(!lq_tcg_terminal_runtime_released() || !lq_tcg_machine_cache_closed() || !lq_tcg_reset_root_closed())return -EBUSY;
    LqTcgGlobalSpaces spaces={0};int status=lq_tcg_retire_global_spaces(&spaces);
    if(status)return status;
    if(!spaces.views_grace_complete)return -EBUSY;
    if(lq_qom_root_terminal){*output=lq_qom_root_progress;return 0;}
    if(!lq_qom_public_root)return -EBUSY;
    GPtrArray *nodes=g_ptr_array_new();GHashTable *seen=g_hash_table_new(g_direct_hash,g_direct_equal);
    unsigned roots=lq_qom_internal_root?2:1;
    bool ready=lq_qom_collect(nodes,seen,lq_qom_public_root) &&
        (!lq_qom_internal_root || lq_qom_collect(nodes,seen,lq_qom_internal_root)) && lq_qom_container_tree(nodes,seen);
    if(!ready){g_hash_table_unref(seen);g_ptr_array_free(nodes,true);return -EBUSY;}
    /* Every parent precedes its descendants, so reverse order is safe even
     * for deep trees. No arbitrary finalizer/unparent callback was accepted. */
    lq_qom_public_root=NULL;lq_qom_internal_root=NULL;lq_qom_root_terminal=true;
    unsigned count=nodes->len;
    for(unsigned i=count;i>0;--i){
        Object *object=g_ptr_array_index(nodes,i-1);
        if(object->parent)object_unparent(object);else object_unref(object);
    }
    g_hash_table_unref(seen);g_ptr_array_free(nodes,true);
    lq_qom_root_progress=(LqTcgQomRoots){.roots=roots,.objects=count,.closed=true};
    *output=lq_qom_root_progress;return 0;
}
