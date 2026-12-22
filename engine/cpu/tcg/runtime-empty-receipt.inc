/* Composed after runtime_empty.inc in the inventory-bound RR unit.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "runtime_quiescence.h"
bool lq_tcg_empty_io_cleanup_complete(void)
{
    return bql_locked() && empty_io_phase==2 && !first_cpu && !current_cpu &&
        !qatomic_read(&rr_fiber_cpu) && !qatomic_read(&lq_rcu_fiber_started) &&
        qatomic_read(&lq_stop_io_done) && qatomic_read(&lq_stop_detached);
}
