/* Exact native legacy-handler identity and registration multiplicity.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "runtime_reset.h"
typedef struct LqLegacyMatch {
    void (*handler)(void *);void *opaque;unsigned count;Object *object;
} LqLegacyMatch;
static void lq_legacy_match(Object *object,void *opaque,ResetType type)
{
    LqLegacyMatch *match=opaque;
    LegacyReset *legacy=LEGACY_RESET(object_dynamic_cast(object,TYPE_LEGACY_RESET));
    if(legacy && legacy->func==match->handler && legacy->opaque==match->opaque){++match->count;match->object=object;}
}
static LqLegacyMatch lq_legacy_find(void (*handler)(void *),void *opaque)
{
    assert(bql_locked());Object *root=OBJECT(get_root_reset_container());
    LqLegacyMatch match={.handler=handler,.opaque=opaque};
    RESETTABLE_GET_CLASS(root)->child_foreach(root,lq_legacy_match,&match,RESET_TYPE_COLD);return match;
}
unsigned lq_tcg_reset_handler_count(void (*handler)(void *),void *opaque)
{ return lq_legacy_find(handler,opaque).count; }
Object *lq_tcg_reset_handler_object(void (*handler)(void *),void *opaque)
{ LqLegacyMatch match=lq_legacy_find(handler,opaque);return match.count==1?match.object:NULL; }
