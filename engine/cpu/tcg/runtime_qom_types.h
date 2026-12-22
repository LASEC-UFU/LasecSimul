/* Ownership inventory before terminal type-table destruction.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_RUNTIME_QOM_TYPES_H
#define LQEMU_RUNTIME_QOM_TYPES_H
#include "qemu/typedefs.h"
#include <stdbool.h>
typedef struct ObjectProperty ObjectProperty;
typedef struct LqTcgQomTypes {
    unsigned indexed,descriptors,synthetic,classes,properties,owned_payloads,unclassified_payloads;
    unsigned borrowed_payloads,properties_disposed,payloads_disposed;
    bool instances_closed,inventory_valid,properties_closed;
} LqTcgQomTypes;
/* Own allocation returned by one of the native class-property factories.
 * This records ownership only; it never invokes a per-instance release. */
void lq_tcg_qom_class_payload_owned(ObjectClass *,void *,const char *);
/* Original runtime owner + BQL, after instance admission has closed.
 * Caller also quiesces type/class readers and mutations. Visitor callbacks
 * must not initialize, register or alter classes/properties.
 * Read-only inventory; no lazy class initialization and no type destruction. */
int lq_tcg_inventory_qom_types(LqTcgQomTypes *);
/* Borrowed by a native factory: records a property identity, never ownership
 * of the payload, which may be shared by multiple class properties. */
ObjectProperty *lq_tcg_qom_class_property_borrowed(ObjectClass *,ObjectProperty *,void *,const char *);
typedef enum LqTcgQomPayloadKind { LQ_QOM_NONE,LQ_QOM_OWNED,LQ_QOM_BORROWED,LQ_QOM_UNKNOWN } LqTcgQomPayloadKind;
/* Each initialized class emits its properties, or one NULL-property row for
 * an empty table. Read-only callback; no borrowed pointer may outlive close. */
int lq_tcg_visit_qom_property_ownership(void (*)(ObjectClass *,ObjectProperty *,LqTcgQomPayloadKind,void *),void *);
/* Original owner+BQL, all class/type/property readers and mutations stopped,
 * no retained iterators/property pointers or extra property-table references.
 * Refuses unknown payloads without mutation. Releases native property tables
 * and their metadata/default values, plus ONLY explicitly owned wrappers.
 * Class/type descriptors and their other allocations remain alive. */
int lq_tcg_retire_qom_properties(LqTcgQomTypes *);
int lq_tcg_visit_qom_types(void (*)(const char *,const char *,bool,bool,unsigned,unsigned,unsigned,void *),void *);
#endif
