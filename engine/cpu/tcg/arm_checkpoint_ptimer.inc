/* Appended to the ptimer owner. No queue rewrite during checkpoint abort.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "arm_checkpoint.h"
int lq_tcg_arm_checkpoint_ptimer_unchanged(ptimer_state *s,const LqTcgControllerSnapshot *p)
{
    if(!p)return -EINVAL;
    int status=lq_tcg_arm_restore_ptimer_check(s);if(status)return status;
    if(s->enabled!=p->timer_enabled || s->limit!=p->timer_limit || s->delta!=p->timer_delta ||
       s->period!=p->timer_period || s->period_frac!=p->timer_period_frac ||
       s->last_event!=p->timer_last || s->next_event!=p->timer_next ||
       timer_expire_time_ns(s->timer)!=p->timer_expiry)return -EXDEV;
    return 0;
}

#include "direct_checkpoint_ptimer.inc"
