/* Appended to the inventory-bound native RR unit; use its real stop state.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "runtime_empty.h"
#include "runtime_shutdown.h"
static unsigned empty_io_phase,empty_io_thread;
int lq_tcg_empty_io_cleanup_begin(void)
{
    if(!bql_locked())return -EINVAL;
    if(first_cpu || current_cpu || qatomic_read(&rr_fiber_cpu) ||
       qatomic_read(&lq_rcu_fiber_started) || rr_kick_vcpu_timer ||
       lq_tcg_runtime_live_graphs())return -EBUSY;
    if(empty_io_phase)return empty_io_thread==qemu_get_thread_id()?0:-EPERM;
    if(lqemu_inproc_negotiate_stop_protocol()!=2)return -ENOTSUP;
    lq_tcg_runtime_begin_closing();
    empty_io_thread=qemu_get_thread_id();empty_io_phase=1;
    qatomic_set(&rr_fiber_exit_requested,true);
    qatomic_set(&lq_stop_parked,true);
    lqemu_inproc_io_cleanup_begin();
    return 0;
}
int lq_tcg_empty_io_cleanup_done(void)
{
    if(!bql_locked() || !empty_io_phase)return -EINVAL;
    if(empty_io_thread!=qemu_get_thread_id())return -EPERM;
    if(first_cpu || current_cpu || qatomic_read(&rr_fiber_cpu) ||
       qatomic_read(&lq_rcu_fiber_started) || lq_tcg_runtime_live_graphs())return -EBUSY;
    if(empty_io_phase==2)return 0;
    qatomic_set(&lq_stop_io_done,true);qatomic_set(&lq_stop_detached,true);
    qemu_cond_destroy(&lq_stop_cond);empty_io_phase=2;
    fprintf(stderr,"[LQEMU] Empty I/O cleanup synchronized; no CPU owner created\n");
    return 0;
}
