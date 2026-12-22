/* Replace the two native singleton accessors without dangling raw caches.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "runtime_qom.h"
static Object *lq_qom_public_root,*lq_qom_internal_root;
static bool lq_qom_root_terminal;
Object *object_get_root(void)
{
    assert(!lq_qom_root_terminal);
    if(!lq_qom_public_root)lq_qom_public_root=object_new("container");
    return lq_qom_public_root;
}
Object *object_get_objects_root(void)
{ return container_get(object_get_root(),"/objects"); }
Object *object_get_internal_root(void)
{
    assert(!lq_qom_root_terminal);
    if(!lq_qom_internal_root)lq_qom_internal_root=object_new("container");
    return lq_qom_internal_root;
}
Object *lq_tcg_qom_root_peek(bool internal)
{ return internal?lq_qom_internal_root:lq_qom_public_root; }
bool lq_tcg_qom_roots_closed(void)
{ return lq_qom_root_terminal && !lq_qom_public_root && !lq_qom_internal_root; }
