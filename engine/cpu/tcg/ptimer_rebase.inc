/* SPDX-License-Identifier: GPL-3.0-or-later
 * Appended to the inventory-bound native hw/core/ptimer.c. Its private layout
 * and timer implementation are used directly, never duplicated here.
 */
#include "qemu/main-loop.h"
#include "ptimer_rebase.h"

int lq_tcg_ptimer_rebase(ptimer_state *s, int64_t shift_ns, bool apply)
{
    if (!bql_locked() || !s || shift_ns < 0 || s->in_transaction || !s->timer ||
        s->enabled > 2) {
        return -EINVAL;
    }
    bool pending = timer_pending(s->timer);
    uint64_t expiry = pending ? timer_expire_time_ns(s->timer) : 0;
    if (s->last_event > INT64_MAX - shift_ns ||
        s->next_event > INT64_MAX - shift_ns ||
        (pending && expiry > (uint64_t)(INT64_MAX - shift_ns))) {
        return -ERANGE;
    }
    if (apply && shift_ns) {
        s->last_event += shift_ns;
        s->next_event += shift_ns;
        if (pending) {
            timer_mod_ns(s->timer, expiry + shift_ns);
        }
    }
    return 0;
}
