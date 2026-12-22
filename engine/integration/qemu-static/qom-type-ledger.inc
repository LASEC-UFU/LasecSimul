/* Tracks registered descriptors AND private synthetic interface descriptors.
 * Included after native TypeImpl and table declarations.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/main-loop.h"
#include "runtime_qom_types.h"
#include "runtime_qom_instances.h"
#include "runtime_spaces.h"
typedef struct LqQomClassPayload { ObjectClass *owner;void *allocation;const char *factory; } LqQomClassPayload;
static GPtrArray *lq_qom_type_nodes;
static GHashTable *lq_qom_payloads;
typedef struct LqQomBorrowedPayload { ObjectClass *owner;ObjectProperty *property;void *payload;const char *factory; } LqQomBorrowedPayload;
static GHashTable *lq_qom_borrowed;
static bool lq_qom_properties_closing,lq_qom_properties_closed;
static LqTcgQomTypes lq_qom_property_receipt;
static inline void lq_qom_properties_admit(void)
{
    if(qatomic_load_acquire(&lq_qom_properties_closing))g_error("QOM class property operation after terminal retirement");
}
ObjectProperty *lq_tcg_qom_class_property_borrowed(ObjectClass *owner,ObjectProperty *property,void *payload,const char *factory)
{
    lq_qom_properties_admit();
    if(!owner || !property || property->opaque!=payload || !factory)g_error("Invalid QOM borrowed property record");
    if(!payload)return property;
    if(!lq_qom_borrowed)lq_qom_borrowed=g_hash_table_new(g_direct_hash,g_direct_equal);
    if(g_hash_table_contains(lq_qom_borrowed,property))g_error("Duplicate QOM borrowed property record");
    LqQomBorrowedPayload *record=g_new(LqQomBorrowedPayload,1);*record=(LqQomBorrowedPayload){owner,property,payload,factory};
    g_hash_table_insert(lq_qom_borrowed,property,record);return property;
}
static void lq_qom_type_created(TypeImpl *type)
{
    if(!lq_qom_type_nodes)lq_qom_type_nodes=g_ptr_array_new();
    g_ptr_array_add(lq_qom_type_nodes,type);
}
void lq_tcg_qom_class_payload_owned(ObjectClass *owner,void *allocation,const char *factory)
{
    lq_qom_properties_admit();
    if(!owner || !allocation || !factory)g_error("Invalid QOM class payload ownership");
    if(!lq_qom_payloads)lq_qom_payloads=g_hash_table_new(g_direct_hash,g_direct_equal);
    if(g_hash_table_contains(lq_qom_payloads,allocation))g_error("Duplicate QOM class payload owner");
    LqQomClassPayload *record=g_new(LqQomClassPayload,1);*record=(LqQomClassPayload){owner,allocation,factory};
    g_hash_table_insert(lq_qom_payloads,allocation,record);
}
static int lq_qom_types_ready(void)
{
    if(!bql_locked())return -EPERM;
    LqTcgQomInstances instances={0};int status=lq_tcg_qom_instances_stats(&instances);if(status)return status;
    if(!instances.closed || instances.live || instances.retiring || instances.operations)return -EBUSY;
    LqTcgGlobalSpaces spaces={0};status=lq_tcg_retire_global_spaces(&spaces);if(status)return status;
    if(!lq_qom_type_nodes || !lq_qom_type_nodes->len || enumerating_types)return -EBUSY;
    return 0;
}
int lq_tcg_inventory_qom_types(LqTcgQomTypes *output)
{
    if(!output)return -EINVAL;
    int status=lq_qom_types_ready();if(status)return status;
    if(qatomic_load_acquire(&lq_qom_properties_closed)){*output=lq_qom_property_receipt;return 0;}
    if(qatomic_load_acquire(&lq_qom_properties_closing))return -EAGAIN;
    GHashTable *index=type_table_get(),*types=g_hash_table_new(g_direct_hash,g_direct_equal),*classes=g_hash_table_new(g_direct_hash,g_direct_equal),*property_tables=g_hash_table_new(g_direct_hash,g_direct_equal),*used_payloads=g_hash_table_new(g_direct_hash,g_direct_equal),*used_borrowed=g_hash_table_new(g_direct_hash,g_direct_equal);
    LqTcgQomTypes value={.indexed=g_hash_table_size(index),.descriptors=lq_qom_type_nodes->len,.owned_payloads=lq_qom_payloads?g_hash_table_size(lq_qom_payloads):0,.instances_closed=true,.inventory_valid=true};
    for(unsigned i=0;i<lq_qom_type_nodes->len;++i){
        TypeImpl *type=g_ptr_array_index(lq_qom_type_nodes,i);
        if(!type || !type->name || !g_hash_table_add(types,type)){status=-EINVAL;goto done;}
        if(type->class && !g_hash_table_add(classes,type->class)){status=-EINVAL;goto done;}
    }
    for(unsigned i=0;i<lq_qom_type_nodes->len;++i){
        TypeImpl *type=g_ptr_array_index(lq_qom_type_nodes,i);ObjectClass *klass=type->class;
        bool indexed=g_hash_table_lookup(index,type->name)==type;
        if(!indexed){++value.synthetic;if(!klass){status=-EINVAL;goto done;}}
        if(type->parent_type && !g_hash_table_contains(types,type->parent_type)){status=-EINVAL;goto done;}
        if(!klass)continue;
        if(klass->type!=type || type->class_size<sizeof(ObjectClass) || !klass->properties || !g_hash_table_add(property_tables,klass->properties)){status=-EINVAL;goto done;}
        if(!indexed){
            if(type->class_size<sizeof(InterfaceClass) || type->instance_size || !type->abstract){status=-EINVAL;goto done;}
            InterfaceClass *interface=(InterfaceClass *)klass;
            if(!g_hash_table_contains(classes,interface->concrete_class) || !g_hash_table_contains(types,interface->interface_type)){status=-EINVAL;goto done;}
        }
        ++value.classes;
        for(GSList *entry=klass->interfaces;entry;entry=entry->next)if(!g_hash_table_contains(classes,entry->data)){status=-EINVAL;goto done;}
        GHashTableIter iter;ObjectProperty *property;g_hash_table_iter_init(&iter,klass->properties);
        while(g_hash_table_iter_next(&iter,NULL,(gpointer *)&property)){
            ++value.properties;if(!property->opaque)continue;
            LqQomClassPayload *record=lq_qom_payloads?g_hash_table_lookup(lq_qom_payloads,property->opaque):NULL;
            LqQomBorrowedPayload *borrowed=lq_qom_borrowed?g_hash_table_lookup(lq_qom_borrowed,property):NULL;
            if(record && borrowed){status=-EINVAL;goto done;}
            if(record){if(record->owner!=klass || !g_hash_table_add(used_payloads,record->allocation)){status=-EINVAL;goto done;}}
            else if(borrowed){
                if(borrowed->owner!=klass || borrowed->property!=property || borrowed->payload!=property->opaque || !g_hash_table_add(used_borrowed,property)){status=-EINVAL;goto done;}
                ++value.borrowed_payloads;
            }else ++value.unclassified_payloads;
        }
    }
    if(value.indexed+value.synthetic!=value.descriptors || g_hash_table_size(used_payloads)!=value.owned_payloads || g_hash_table_size(used_borrowed)!=(lq_qom_borrowed?g_hash_table_size(lq_qom_borrowed):0)){status=-EINVAL;goto done;}
    *output=value;
done:
    g_hash_table_unref(used_borrowed);g_hash_table_unref(used_payloads);g_hash_table_unref(property_tables);g_hash_table_unref(classes);g_hash_table_unref(types);return status;
}
int lq_tcg_visit_qom_types(void (*visit)(const char *,const char *,bool,bool,unsigned,unsigned,unsigned,void *),void *opaque)
{
    if(!visit)return -EINVAL;
    LqTcgQomTypes inventory={0};int status=lq_tcg_inventory_qom_types(&inventory);if(status)return status;
    if(qatomic_load_acquire(&lq_qom_properties_closing))return -ESHUTDOWN;
    GHashTable *index=type_table_get();enumerating_types=true;
    for(unsigned i=0;i<lq_qom_type_nodes->len;++i){
        TypeImpl *type=g_ptr_array_index(lq_qom_type_nodes,i);
        unsigned owned=0;
        if(type->class && lq_qom_payloads){
            GHashTableIter iter;ObjectProperty *property;g_hash_table_iter_init(&iter,type->class->properties);
            while(g_hash_table_iter_next(&iter,NULL,(gpointer *)&property))owned+=property->opaque && g_hash_table_contains(lq_qom_payloads,property->opaque);
        }
        visit(type->name,type->parent?type->parent:"",g_hash_table_lookup(index,type->name)==type,type->class!=NULL,type->class?type->class_size:0,type->class?g_hash_table_size(type->class->properties):0,owned,opaque);
    }
    enumerating_types=false;return 0;
}

int lq_tcg_visit_qom_property_ownership(void (*visit)(ObjectClass *,ObjectProperty *,LqTcgQomPayloadKind,void *),void *opaque)
{
    if(!visit)return -EINVAL;
    LqTcgQomTypes inventory={0};int status=lq_tcg_inventory_qom_types(&inventory);if(status)return status;
    if(qatomic_load_acquire(&lq_qom_properties_closing))return -ESHUTDOWN;
    enumerating_types=true;
    for(unsigned i=0;i<lq_qom_type_nodes->len;++i){
        TypeImpl *type=g_ptr_array_index(lq_qom_type_nodes,i);ObjectClass *klass=type->class;if(!klass)continue;
        if(!g_hash_table_size(klass->properties)){visit(klass,NULL,LQ_QOM_NONE,opaque);continue;}
        GHashTableIter iter;ObjectProperty *property;g_hash_table_iter_init(&iter,klass->properties);
        while(g_hash_table_iter_next(&iter,NULL,(gpointer *)&property)){
            LqTcgQomPayloadKind kind=!property->opaque?LQ_QOM_NONE:lq_qom_payloads && g_hash_table_contains(lq_qom_payloads,property->opaque)?LQ_QOM_OWNED:lq_qom_borrowed && g_hash_table_contains(lq_qom_borrowed,property)?LQ_QOM_BORROWED:LQ_QOM_UNKNOWN;
            visit(klass,property,kind,opaque);
        }
    }
    enumerating_types=false;return 0;
}
