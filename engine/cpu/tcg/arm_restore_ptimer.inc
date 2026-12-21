/* Appended after the full accepted ptimer and owned Core routing helper.
 * Private timer layout/ownership stay in their original translation unit.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "arm_restore.h"
int lq_tcg_arm_restore_ptimer_check(ptimer_state *s)
{
    if (!bql_locked() || !s || !s->timer) return -EINVAL;
    if (core_find(s) || s->in_transaction || s->need_reload) return -EBUSY;
    unsigned policy = PTIMER_POLICY_WRAP_AFTER_ONE_PERIOD | PTIMER_POLICY_NO_COUNTER_ROUND_DOWN |
                      PTIMER_POLICY_NO_IMMEDIATE_RELOAD | PTIMER_POLICY_TRIGGER_ONLY_ON_DECREMENT;
    return s->policy_mask == policy ? 0 : -ENOTSUP;
}
void lq_tcg_arm_restore_ptimer_commit(ptimer_state *s, const LqTcgControllerSnapshot *plan)
{
    g_assert(lq_tcg_arm_restore_ptimer_check(s) == 0);
    s->enabled = plan->timer_enabled;s->limit = plan->timer_limit;s->delta = plan->timer_delta;
    s->period = plan->timer_period;s->period_frac = plan->timer_period_frac;
    s->last_event = plan->timer_last;s->next_event = plan->timer_next;
    s->need_reload = false;
    if (s->enabled) timer_mod_ns(s->timer, plan->timer_expiry);
    else timer_del(s->timer);
}
