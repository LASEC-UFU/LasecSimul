/* Terminal ownerless global-region retirement, composed into physmem.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "runtime_spaces.h"
#include "qom/object.h"
static bool lq_global_regions_retired;
static bool lq_global_region_owned(MemoryRegion *region,Object *parent)
{
    return region && OBJECT(region)->parent==parent && parent &&
        qatomic_load_acquire(&OBJECT(region)->ref)==1 && !OBJECT(region)->free &&
        !region->owner && !region->container && !region->alias &&
        !region->mapped_via_alias && !region->ram_block &&
        QTAILQ_EMPTY(&region->subregions) && !region->ioeventfd_nb &&
        QTAILQ_EMPTY(&region->coalesced);
}
int lq_tcg_retire_global_regions(unsigned *output)
{
    if(!output)return -EINVAL;
    if(!bql_locked())return -EPERM;
    LqTcgMemoryViewStats views={0};
    int status=lq_tcg_memory_view_stats(&views);
    if(status)return status;
    if(!views.closed || views.live || views.created!=views.disposed)return -EBUSY;
    /* The already completed space operation also checks its original owner.
     * Never use this call to start space retirement as a side effect. */
    LqTcgGlobalSpaces spaces={0};
    status=lq_tcg_retire_global_spaces(&spaces);
    if(status)return status;
    if(!spaces.views_grace_complete)return -EBUSY;
    if(lq_global_regions_retired){*output=2;return 0;}
    Object *parent=object_resolve_path("/machine/unattached",NULL);
    if(!lq_global_region_owned(system_memory,parent) ||
       !lq_global_region_owned(system_io,parent) || system_memory==system_io)return -EBUSY;
    MemoryRegion *memory=system_memory,*io=system_io;
    /* object_initialize supplied caller-owned storage, so QOM finalizes but
     * does not release either buffer. Clear raw globals before freeing them. */
    system_memory=NULL;system_io=NULL;
    object_unparent(OBJECT(memory));object_unparent(OBJECT(io));
    g_free(memory);g_free(io);
    lq_global_regions_retired=true;*output=2;return 0;
}
