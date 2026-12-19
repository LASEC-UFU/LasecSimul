/* The I/O owner has stopped its services; this CPU owner has not detached.
 * SPDX-License-Identifier: GPL-3.0-or-later */
bool lqemu_cpu_debug_cleanup_ready(void)
{
    assert(bql_locked());
    return lq_stop_negotiated && qatomic_read(&lq_stop_parked) &&
           qatomic_read(&lq_stop_io_done) && !qatomic_read(&lq_stop_detached);
}
