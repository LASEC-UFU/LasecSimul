/* Appended to the ptimer owner; read-only and never reorders a timer queue.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "direct_checkpoint_capture.h"
int lq_direct_checkpoint_ptimer(ptimer_state *s,LqTcgControllerSnapshot *out)
{
    if(!out)return -EINVAL;
    int status=lq_tcg_arm_restore_ptimer_check(s);if(status)return status;
    int64_t expiry=timer_expire_time_ns(s->timer);
    if(s->enabled>1 || s->limit>0xffffff || s->delta>0xffffff ||
       s->period<0 || s->period>UINT32_MAX || s->last_event<0 ||
       s->next_event<s->last_event ||
       (s->enabled?expiry!=s->next_event:expiry!=-1))return -ENOTSUP;
    out->timer_enabled=s->enabled;out->timer_limit=s->limit;out->timer_delta=s->delta;
    out->timer_period_frac=s->period_frac;out->timer_period=s->period;
    out->timer_last=s->last_event;out->timer_next=s->next_event;out->timer_expiry=expiry;
    return 0;
}
