/* Appended after the inventory-bound NVIC and snapshot-priority helper.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "arm_restore.h"
#include "qemu/main-loop.h"
void lq_tcg_arm_restore_irq_commit(NVICState *s, const LqTcgControllerSnapshot *plan)
{
    g_assert(bql_locked() && plan->num_irq == s->num_irq);
    for (unsigned i = 0; i < NVIC_MAX_VECTORS; ++i) {
        const LqTcgSnapshotVector *v = &plan->vectors[i];
        s->vectors[i] = (VecInfo){.prio=v->priority,.enabled=v->enabled,
                                 .pending=v->pending,.active=v->active,.level=v->level};
    }
    s->prigroup[M_REG_NS] = plan->priority_group;
    nvic_irq_update(s);
}
