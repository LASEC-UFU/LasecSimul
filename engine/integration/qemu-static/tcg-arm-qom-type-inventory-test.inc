/* Type ownership coverage without manufacturing an object or lazy classes.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "runtime_qom_types.h"
#include "hw/resettable.h"
#include "qapi/util.h"
static uint32_t types_borrowed=0xc0deface;
#if !LQ_QOM_PROPERTIES
static unsigned types_seen,types_private,types_initialized,types_probe,types_probe_interface,types_owned,types_properties;
#endif
static char *types_string(Object *object,Error **error){return g_strdup("owned wrapper");}
static bool types_bool(Object *object,Error **error){return true;}
static int types_enum(Object *object,Error **error){return 0;}
static void types_tm(Object *object,struct tm *value,Error **error){memset(value,0,sizeof(*value));}
static const char *const types_names[]={"zero"};
static const QEnumLookup types_lookup={.array=types_names,.size=1};
static void types_class_init(ObjectClass *klass,void *data)
{
    object_class_property_add_str(klass,"owned-string",types_string,NULL);
    object_class_property_add_bool(klass,"owned-bool",types_bool,NULL);
    object_class_property_add_enum(klass,"owned-enum","probe-enum",&types_lookup,types_enum,NULL);
    object_class_property_add_tm(klass,"owned-tm",types_tm);
    object_class_property_add_link(klass,"owned-link",TYPE_OBJECT,0,NULL,0);
    object_class_property_add_uint32_ptr(klass,"borrowed-number",&types_borrowed,OBJ_PROP_FLAG_READ);
}
static void types_setup(void)
{
    LqTcgQomTypes value,saved;memset(&value,0x5a,sizeof(value));memcpy(&saved,&value,sizeof(value));
    CHECK(lq_tcg_inventory_qom_types(&value)==-EBUSY && !memcmp(&value,&saved,sizeof(value)));
    static InterfaceInfo interfaces[]={{TYPE_RESETTABLE_INTERFACE},{NULL}};
    static const TypeInfo probe={.name="lqemu-type-inventory-probe",.parent=TYPE_OBJECT,.abstract=true,.class_init=types_class_init,
        .interfaces=interfaces};
    type_register_static(&probe);CHECK(object_class_by_name(probe.name));
}
#if !LQ_QOM_PROPERTIES
static void types_visit(const char *name,const char *parent,bool indexed,bool initialized,unsigned size,unsigned properties,unsigned owned,void *unused)
{
    ++types_seen;types_private+=!indexed;types_initialized+=initialized;types_owned+=owned;types_properties+=properties;
    if(!strcmp(name,"lqemu-type-inventory-probe")){CHECK(indexed && initialized && properties==6 && owned==5);++types_probe;}
    if(!strcmp(name,"lqemu-type-inventory-probe::" TYPE_RESETTABLE_INTERFACE)){CHECK(!indexed && initialized);++types_probe_interface;}
    printf("QOM type: name=%s parent=%s indexed=%d initialized=%d size=%u properties=%u owned=%u\n",name,parent,indexed,initialized,size,properties,owned);
}
static void *types_foreign(void *unused)
{
    LqTcgQomTypes value,saved;memset(&value,0x5a,sizeof(value));memcpy(&saved,&value,sizeof(value));
    bql_lock();CHECK(lq_tcg_inventory_qom_types(&value)==-EPERM && !memcmp(&value,&saved,sizeof(value)));bql_unlock();return NULL;
}
static void types_complete(void)
{
    LqTcgQomTypes value={0},repeat={0};CHECK(lq_tcg_inventory_qom_types(&value)==-EPERM);
    QemuThread foreign;qemu_thread_create(&foreign,"qom-types-foreign",types_foreign,NULL,QEMU_THREAD_JOINABLE);qemu_thread_join(&foreign);
    bql_lock();CHECK(!lq_tcg_inventory_qom_types(&value));CHECK(value.instances_closed && value.inventory_valid);
    CHECK(value.indexed+value.synthetic==value.descriptors && value.synthetic>0 && value.classes>0 && value.properties>0 && value.owned_payloads>0 && value.unclassified_payloads>0);
    CHECK(!lq_tcg_visit_qom_types(types_visit,NULL));CHECK(types_seen==value.descriptors && types_private==value.synthetic && types_initialized==value.classes && types_probe==1 && types_probe_interface==1 && types_owned==value.owned_payloads && types_properties==value.properties);
    CHECK(types_borrowed==0xc0deface);CHECK(!lq_tcg_inventory_qom_types(&repeat) && !memcmp(&value,&repeat,sizeof(value)));
    printf("ARM QOM types: indexed=%u descriptors=%u synthetic=%u classes=%u properties=%u owned=%u unclassified=%u instancesClosed=1 borrowed=intact repeat=1 foreign=refused\n",value.indexed,value.descriptors,value.synthetic,value.classes,value.properties,value.owned_payloads,value.unclassified_payloads);bql_unlock();
}

#endif
