/* Detach only the empty successful-bootstrap ROM reset registration.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/main-loop.h"
#include "runtime_reset.h"
#include "hw/resettable.h"
static int lq_rom_reset_child(Object *object,void *opaque){++*(unsigned *)opaque;return 0;}
bool lq_tcg_rom_reset_ready(void)
{
    if(!bql_locked() || roms_loaded!=1 || fw_cfg || !QTAILQ_EMPTY(&roms) ||
       lq_tcg_reset_handler_count(rom_reset,NULL)!=1)return false;
    Object *handler=lq_tcg_reset_handler_object(rom_reset,NULL);
    if(!handler || handler->parent || qatomic_read(&handler->ref)!=1)return false;
    unsigned children=0;object_child_foreach(handler,lq_rom_reset_child,&children);
    ResettableState *state=RESETTABLE_GET_CLASS(handler)->get_state(handler);
    return !children && state && !state->count && !state->hold_phase_pending && !state->exit_phase_in_progress;
}
Object *lq_tcg_rom_reset_object(void)
{ assert(bql_locked());return lq_tcg_reset_handler_object(rom_reset,NULL); }
void lq_tcg_rom_reset_detach(void)
{
    assert(lq_tcg_rom_reset_ready());qemu_unregister_reset(rom_reset,NULL);
    /* Keep roms_loaded terminal: rom_insert must never accept new images. */
}
