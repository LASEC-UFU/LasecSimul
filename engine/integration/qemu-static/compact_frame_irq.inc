/* Appended to the real NVIC owner, not a copied controller implementation.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "compact_frame.h"
void lq_compact_nvic_commit(NVICState *s,const NVICState *old)
{
    g_assert(bql_locked() && s->cpu==old->cpu && s->num_irq==old->num_irq);
    memcpy(s->vectors,old->vectors,sizeof(s->vectors));memcpy(s->sec_vectors,old->sec_vectors,sizeof(s->sec_vectors));
    memcpy(s->prigroup,old->prigroup,sizeof(s->prigroup));memcpy(s->itns,old->itns,sizeof(s->itns));s->lockup=old->lockup;
    nvic_irq_update(s);
}
