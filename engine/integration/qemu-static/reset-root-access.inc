/* Terminal reset singleton; replaces only the inventory-bound accessor.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/main-loop.h"
#include "runtime_reset.h"
#include "runtime_machine.h"
#include "runtime_spaces.h"
#include "hw/boards.h"
#include "exec/address-spaces.h"
static ResettableContainer *lq_root_reset_container;
static bool lq_reset_root_terminal;
static ResettableContainer *get_root_reset_container(void)
{
    assert(!lq_reset_root_terminal);
    if(!lq_root_reset_container)
        lq_root_reset_container=RESETTABLE_CONTAINER(object_new(TYPE_RESETTABLE_CONTAINER));
    return lq_root_reset_container;
}
Object *lq_tcg_reset_root_peek(void){return (Object *)lq_root_reset_container;}
bool lq_tcg_reset_root_closed(void){return lq_reset_root_terminal && !lq_root_reset_container;}
static int lq_reset_root_child(Object *object,void *opaque){++*(unsigned *)opaque;return 0;}
int lq_tcg_retire_reset_root(unsigned *output)
{
    if(!output)return -EINVAL;
    if(!bql_locked())return -EPERM;
    if(!lq_tcg_terminal_runtime_released() || current_machine || lq_tcg_default_bus_peek() ||
       !lq_tcg_machine_cache_closed() || get_system_memory() || get_system_io())return -EBUSY;
    LqTcgGlobalSpaces spaces={0};int status=lq_tcg_retire_global_spaces(&spaces);
    if(status)return status;
    if(!spaces.views_grace_complete)return -EBUSY;
    if(lq_reset_root_terminal){*output=2;return 0;}
    Object *root=(Object *)lq_root_reset_container;
    if(!root || root->parent || qatomic_read(&root->ref)!=1 ||
       strcmp(object_get_typename(root),TYPE_RESETTABLE_CONTAINER))return -EBUSY;
    unsigned children=0;object_child_foreach(root,lq_reset_root_child,&children);
    LqTcgResetContainerView view={0};lq_tcg_reset_container_view(lq_root_reset_container,&view);
    if(children || view.entries!=1 || view.reset_count || view.hold_pending || view.exit_pending || !lq_tcg_rom_reset_ready())return -EBUSY;
    lq_tcg_rom_reset_detach();
    lq_root_reset_container=NULL;lq_reset_root_terminal=true;object_unref(root);
    *output=2;return 0;
}
