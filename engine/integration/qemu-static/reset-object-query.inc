/* Inspect actual reset-container membership without invoking callbacks.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "runtime_machine.h"
#include "qemu/main-loop.h"
typedef struct LqResetCount { Object *target;unsigned count; } LqResetCount;
static void lq_count_reset_object(Object *object,void *opaque,ResetType type)
{ LqResetCount *value=opaque;if(object==value->target)++value->count; }
unsigned lq_tcg_reset_object_count(Object *object)
{
    assert(bql_locked());Object *root=OBJECT(get_root_reset_container());
    LqResetCount value={.target=object};
    RESETTABLE_GET_CLASS(root)->child_foreach(root,lq_count_reset_object,&value,RESET_TYPE_COLD);
    return value.count;
}
