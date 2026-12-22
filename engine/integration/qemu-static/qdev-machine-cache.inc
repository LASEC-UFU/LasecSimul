/* Replace the cached machine accessor in the inventory-bound qdev unit.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "runtime_machine.h"
static Object *lq_cached_machine;
static bool lq_machine_cache_terminal;
Object *qdev_get_machine(void)
{
    assert(!lq_machine_cache_terminal);
    if(!lq_cached_machine)lq_cached_machine=container_get(object_get_root(),"/machine");
    return lq_cached_machine;
}
bool lq_tcg_machine_cache_matches(Object *machine)
{ return !lq_machine_cache_terminal && (!lq_cached_machine || lq_cached_machine==machine); }
void lq_tcg_machine_cache_close(Object *machine)
{
    assert(bql_locked() && lq_tcg_machine_cache_matches(machine));
    lq_cached_machine=NULL;lq_machine_cache_terminal=true;
}
bool lq_tcg_machine_cache_closed(void)
{ return lq_machine_cache_terminal && !lq_cached_machine; }
