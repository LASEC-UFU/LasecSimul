/* Property-table closure with explicit owned/borrowed lifetime evidence.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "runtime_qom_types.h"
static ObjectClass *properties_probe,*properties_classes[1024],*properties_last_class;
static uintptr_t properties_property_watch[1024],properties_payload_watch[1024],properties_table_watch[1024],properties_borrowed[1024],properties_default;
static unsigned properties_property_count,properties_payload_count,properties_table_count,properties_borrowed_count;
static unsigned properties_property_frees,properties_payload_frees,properties_table_unrefs,properties_default_frees,properties_release_calls;
static uint32_t properties_unknown=0x13572468;
static bool properties_unknown_refused,properties_reader_refused;
static ObjectPropertyIterator properties_iterator;
static bool properties_is_borrowed(void *pointer)
{
    for(unsigned i=0;i<properties_borrowed_count;++i)if(properties_borrowed[i]==(uintptr_t)pointer)return true;
    return false;
}
static void properties_observe_free(void *pointer)
{
    if(!pointer)return;
    CHECK(!properties_is_borrowed(pointer));
    for(unsigned i=0;i<properties_property_count;++i){uintptr_t value=qatomic_read(&properties_property_watch[i]);if(value==(uintptr_t)pointer && qatomic_cmpxchg(&properties_property_watch[i],value,0)==value)qatomic_inc(&properties_property_frees);}
    for(unsigned i=0;i<properties_payload_count;++i){uintptr_t value=qatomic_read(&properties_payload_watch[i]);if(value==(uintptr_t)pointer && qatomic_cmpxchg(&properties_payload_watch[i],value,0)==value)qatomic_inc(&properties_payload_frees);}
    uintptr_t value=qatomic_read(&properties_default);if(value==(uintptr_t)pointer && qatomic_cmpxchg(&properties_default,value,0)==value)qatomic_inc(&properties_default_frees);
}
void __real_g_hash_table_unref(GHashTable *);
void __wrap_g_hash_table_unref(GHashTable *);
void __wrap_g_hash_table_unref(GHashTable *table)
{
    if(table)for(unsigned i=0;i<properties_table_count;++i){uintptr_t value=qatomic_read(&properties_table_watch[i]);if(value==(uintptr_t)table && qatomic_cmpxchg(&properties_table_watch[i],value,0)==value)qatomic_inc(&properties_table_unrefs);}
    __real_g_hash_table_unref(table);
}
static void properties_release(Object *object,const char *name,void *opaque){++properties_release_calls;}
static void properties_setup(void)
{
    LqTcgQomTypes value,saved;memset(&value,0x5a,sizeof(value));memcpy(&saved,&value,sizeof(value));
    CHECK(lq_tcg_retire_qom_properties(&value)==-EBUSY && !memcmp(&value,&saved,sizeof(value)));
    properties_probe=object_class_by_name("lqemu-type-inventory-probe");CHECK(properties_probe);
    object_class_property_add(properties_probe,"unknown-payload","uint32",NULL,NULL,properties_release,&properties_unknown);
    ObjectProperty *borrowed=object_class_property_add(properties_probe,"release-trap","uint32",NULL,NULL,properties_release,&types_borrowed);
    lq_tcg_qom_class_property_borrowed(properties_probe,borrowed,&types_borrowed,"fixture-borrowed");
    ObjectProperty *property=object_class_property_find(properties_probe,"owned-string");CHECK(property);
    object_property_set_default_str(property,"retired-default");CHECK(property->defval);qatomic_set(&properties_default,(uintptr_t)property->defval);
    object_class_property_iter_init(&properties_iterator,properties_probe);
}
static void properties_dump(ObjectClass *klass,ObjectProperty *property,LqTcgQomPayloadKind kind,void *unused)
{
    if(property && kind==LQ_QOM_UNKNOWN)printf("QOM property unclassified: class=%s property=%s type=%s\n",object_class_get_name(klass),property->name,property->type);
}
static void *properties_foreign(void *unused)
{
    LqTcgQomTypes value,saved;memset(&value,0x5a,sizeof(value));memcpy(&saved,&value,sizeof(value));
    bql_lock();CHECK(lq_tcg_retire_qom_properties(&value)==-EPERM && !memcmp(&value,&saved,sizeof(value)));bql_unlock();return NULL;
}
static void properties_collect(ObjectClass *klass,ObjectProperty *property,LqTcgQomPayloadKind kind,void *unused)
{
    if(!properties_reader_refused){
        LqTcgQomTypes value,saved;memset(&value,0x5a,sizeof(value));memcpy(&saved,&value,sizeof(value));
        CHECK(lq_tcg_retire_qom_properties(&value)==-EBUSY && !memcmp(&value,&saved,sizeof(value)));properties_reader_refused=true;
    }
    if(klass!=properties_last_class){
        CHECK(properties_table_count<G_N_ELEMENTS(properties_table_watch));properties_classes[properties_table_count]=klass;
        properties_table_watch[properties_table_count++]=(uintptr_t)klass->properties;properties_last_class=klass;
    }
    if(!property)return;
    CHECK(properties_property_count<G_N_ELEMENTS(properties_property_watch));properties_property_watch[properties_property_count++]=(uintptr_t)property;
    if(kind==LQ_QOM_OWNED){CHECK(properties_payload_count<G_N_ELEMENTS(properties_payload_watch));properties_payload_watch[properties_payload_count++]=(uintptr_t)property->opaque;}
    else if(kind==LQ_QOM_BORROWED){CHECK(properties_borrowed_count<G_N_ELEMENTS(properties_borrowed));properties_borrowed[properties_borrowed_count++]=(uintptr_t)property->opaque;}
    else CHECK(kind==LQ_QOM_NONE);
}
static void properties_retry(const LqTcgRuntimeRoots *state)
{
    CHECK(state->instances.closed && !state->types.properties_closed && !properties_unknown_refused);
    LqTcgQomTypes inventory={0},value,saved;CHECK(!lq_tcg_inventory_qom_types(&inventory));
    if(inventory.unclassified_payloads!=1)CHECK(!lq_tcg_visit_qom_property_ownership(properties_dump,NULL));
    CHECK(inventory.unclassified_payloads==1 && !inventory.properties_closed && !properties_default_frees && !properties_release_calls);
    memset(&value,0x5a,sizeof(value));memcpy(&saved,&value,sizeof(value));CHECK(lq_tcg_retire_qom_properties(&value)==-EBUSY && !memcmp(&value,&saved,sizeof(value)));
    properties_unknown_refused=true;CHECK(g_hash_table_remove(properties_probe->properties,"unknown-payload"));CHECK(!properties_release_calls);
    CHECK(!lq_tcg_inventory_qom_types(&inventory) && !inventory.unclassified_payloads);
    bql_unlock();QemuThread thread;qemu_thread_create(&thread,"qom-property-foreign",properties_foreign,NULL,QEMU_THREAD_JOINABLE);qemu_thread_join(&thread);bql_lock();
    CHECK(!lq_tcg_visit_qom_property_ownership(properties_collect,NULL));CHECK(properties_reader_refused);
    CHECK(properties_property_count==inventory.properties && properties_payload_count==inventory.owned_payloads && properties_borrowed_count==inventory.borrowed_payloads && properties_table_count==inventory.classes);
    printf("ARM QOM properties ready: classes=%u properties=%u owned=%u borrowed=%u unclassified=0 unknown=refused reader=refused\n",inventory.classes,inventory.properties,inventory.owned_payloads,inventory.borrowed_payloads);
}
static void properties_complete(void)
{
    CHECK(properties_unknown_refused && properties_reader_refused);
    CHECK(properties_property_frees==properties_property_count);CHECK(properties_payload_frees==properties_payload_count);
    CHECK(properties_table_unrefs==properties_table_count && properties_default_frees==1 && !properties_release_calls);
    CHECK(types_borrowed==0xc0deface && properties_unknown==0x13572468);
    for(unsigned i=0;i<properties_table_count;++i)CHECK(!properties_classes[i]->properties);
    LqTcgQomTypes denied,saved;memset(&denied,0x5a,sizeof(denied));memcpy(&saved,&denied,sizeof(denied));
    CHECK(lq_tcg_retire_qom_properties(&denied)==-EPERM && !memcmp(&denied,&saved,sizeof(denied)));
    bql_lock();LqTcgQomTypes inventory={0},repeat={0};CHECK(!lq_tcg_inventory_qom_types(&inventory));
    CHECK(inventory.properties_closed && inventory.properties_disposed==properties_property_frees && inventory.payloads_disposed==properties_payload_frees && !inventory.unclassified_payloads);
    CHECK(!lq_tcg_retire_qom_properties(&repeat) && repeat.properties_closed && repeat.properties_disposed==inventory.properties_disposed && repeat.payloads_disposed==inventory.payloads_disposed && repeat.borrowed_payloads==inventory.borrowed_payloads);
    CHECK(lq_tcg_visit_qom_property_ownership(properties_dump,NULL)==-ESHUTDOWN);
    printf("ARM QOM properties: tables=%u properties=%u payloads=%u borrowed=%u defaultFreed=1 fields=null unknown=refused reader=refused foreign=refused releaseCalls=0 repeat=1\n",properties_table_unrefs,properties_property_frees,properties_payload_frees,properties_borrowed_count);
    #if LQ_PROPERTIES_LATE_FIND
    object_class_property_find(properties_probe,"owned-string");CHECK(false);
    #endif
    #if LQ_PROPERTIES_LATE_ADD
    object_class_property_add_str(properties_probe,"late-property",types_string,NULL);CHECK(false);
    #endif
    #if LQ_PROPERTIES_LATE_ITERATOR
    object_property_iter_next(&properties_iterator);CHECK(false);
    #endif
    #if LQ_PROPERTIES_LATE_CLASS_INIT
    object_class_by_name("chardev-vc");CHECK(false);
    #endif
    bql_unlock();
}
