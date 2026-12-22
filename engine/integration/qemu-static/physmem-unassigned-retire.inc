/* Inventory-bound static physmem sentinel, outside QOM parent trees.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "runtime_physmem.h"
#include "runtime_qom.h"
#include "runtime_machine.h"
#include "runtime_spaces.h"
static bool lq_unassigned_retired;
Object *lq_tcg_unassigned_region_peek(void)
{
    Object *object=(Object *)&io_mem_unassigned;
    return !lq_unassigned_retired && object->class?object:NULL;
}
bool lq_tcg_unassigned_region_cleared(void)
{
    static const MemoryRegion zero;
    return lq_unassigned_retired && !memcmp(&io_mem_unassigned,&zero,sizeof(zero));
}
int lq_tcg_retire_unassigned_region(unsigned *output)
{
    if(!output)return -EINVAL;
    if(!bql_locked())return -EPERM;
    if(!lq_tcg_terminal_runtime_released() || !lq_tcg_qom_roots_closed())return -EBUSY;
    LqTcgGlobalSpaces spaces={0};int status=lq_tcg_retire_global_spaces(&spaces);if(status)return status;
    if(!spaces.views_grace_complete)return -EBUSY;
    if(lq_unassigned_retired){*output=1;return 0;}
    MemoryRegion *region=&io_mem_unassigned;Object *object=(Object *)region;
    if(!object->class || object->parent || object->free || qatomic_read(&object->ref)!=1 ||
       region->owner || region->name || region->container || region->alias || region->mapped_via_alias ||
       region->ram_block || region->ops!=&unassigned_mem_ops || !QTAILQ_EMPTY(&region->subregions) ||
       region->ioeventfd_nb || region->ioeventfds || !QTAILQ_EMPTY(&region->coalesced))return -EBUSY;
    lq_unassigned_retired=true;object_unref(object);memset(region,0,sizeof(*region));*output=1;return 0;
}
