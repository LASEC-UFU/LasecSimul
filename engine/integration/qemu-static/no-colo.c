/* COLO replication/failover is outside the MCU library profile.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qapi/qapi-commands-migration.h"
#include "qemu/error-report.h"
#include "migration/colo.h"
#include "migration/failover.h"
#include "net/colo-compare.h"

static void unavailable(Error **errp)
{ error_setg(errp, "COLO is unavailable in the LQEMU MCU library profile"); }
static G_NORETURN void unexpected_worker(void)
{ error_report("LQEMU: excluded COLO worker boundary reached"); abort(); }
bool migration_in_colo_state(void) { return false; }
bool migration_incoming_in_colo_state(void) { return false; }
COLOMode get_colo_mode(void) { return COLO_MODE_NONE; }
COLOStatus *qmp_query_colo_status(Error **errp)
{
    COLOStatus *status = g_new0(COLOStatus, 1);
    status->mode = status->last_mode = COLO_MODE_NONE;
    status->reason = COLO_EXIT_REASON_NONE;
    return status;
}
void qmp_x_colo_lost_heartbeat(Error **errp) { unavailable(errp); }
void qmp_xen_set_replication(bool enable, bool primary, bool has_failover, bool failover, Error **errp)
{ unavailable(errp); }
ReplicationStatus *qmp_query_xen_replication_status(Error **errp)
{ unavailable(errp); return NULL; }
void qmp_xen_colo_do_checkpoint(Error **errp) { unavailable(errp); }
void failover_init_state(void) { }
FailoverStatus failover_get_state(void) { return FAILOVER_STATUS_NONE; }
FailoverStatus failover_set_state(FailoverStatus previous, FailoverStatus next)
{
    if (previous != FAILOVER_STATUS_NONE || next != FAILOVER_STATUS_NONE) { unexpected_worker(); }
    return FAILOVER_STATUS_NONE;
}
bool failover_request_is_active(void) { return false; }
void failover_request_active(Error **errp) { unavailable(errp); }
void colo_checkpoint_delay_set(void) { /* Stored configuration, no timer. */ }
void colo_shutdown(void) { }
void colo_compare_cleanup(void) { }
void colo_do_failover(void) { unexpected_worker(); }
void migrate_start_colo_process(MigrationState *state) { unexpected_worker(); }
void coroutine_fn colo_incoming_co(void) { unexpected_worker(); }
