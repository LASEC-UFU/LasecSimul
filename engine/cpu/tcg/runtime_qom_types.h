/* Ownership inventory before terminal type-table destruction.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_RUNTIME_QOM_TYPES_H
#define LQEMU_RUNTIME_QOM_TYPES_H
#include "qemu/typedefs.h"
#include <stdbool.h>
typedef struct LqTcgQomTypes {
    unsigned indexed,descriptors,synthetic,classes,properties,owned_payloads,unclassified_payloads;
    bool instances_closed,inventory_valid;
} LqTcgQomTypes;
/* Own allocation returned by one of the native class-property factories.
 * This records ownership only; it never invokes a per-instance release. */
void lq_tcg_qom_class_payload_owned(ObjectClass *,void *,const char *);
/* Original runtime owner + BQL, after instance admission has closed.
 * Caller also quiesces type/class readers and mutations. Visitor callbacks
 * must not initialize, register or alter classes/properties.
 * Read-only inventory; no lazy class initialization and no type destruction. */
int lq_tcg_inventory_qom_types(LqTcgQomTypes *);
int lq_tcg_visit_qom_types(void (*)(const char *,const char *,bool,bool,unsigned,unsigned,unsigned,void *),void *);
#endif
