/* Contracts for inactive migration state in the complete MCU runtime.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu-main.h"
#include "sysemu/sysemu.h"
#include "qapi/error.h"
#include "qapi/qapi-commands-migration.h"
#include "migration/blocker.h"
#include "migration/migration.h"
#include "migration/misc.h"
#ifdef LQEMU_RAM_EXCLUDED
#include "migration/ram.h"
#include "sysemu/cpu-throttle.h"
#endif
#ifdef LQEMU_POSTCOPY_EXCLUDED
#include "migration/postcopy-ram.h"
#endif
#ifdef LQEMU_COLO_EXCLUDED
#include "migration/colo.h"
#include "migration/failover.h"
#include "migration/options.h"
#endif
#ifdef LQEMU_REPLICATION_EXCLUDED
#include "block/block-global-state.h"
#include "net/colo-compare.h"
#endif

static unsigned checks, notifications;
#define CHECK(condition) do { if (!(condition)) { fprintf(stderr, "check failed: %s\n", #condition); abort(); } checks++; } while (0)
static int notified(NotifierWithReturn *notify, MigrationEvent *event, Error **errp)
{ notifications++; return 0; }
int qemu_default_main(void)
{
    int status = qemu_main_loop();
    qemu_cleanup(status);
    return status;
}
int (*qemu_main)(void) = qemu_default_main;

int main(int argc, char **argv)
{
    qemu_init(argc, argv);
    MigrationState *state = migrate_get_current();
    MigrationIncomingState *received = migration_incoming_get_current();
    CHECK(state->state == MIGRATION_STATUS_NONE && received->state == MIGRATION_STATUS_NONE);
    CHECK(!received->page_requested && !received->postcopy_remote_fds && !received->from_src_file && !received->to_src_file);
    CHECK(!state->migration_thread_running && !state->to_dst_file);
    CHECK(!migration_is_running() && !migration_is_active() && !migration_is_device());
    CHECK(!migration_in_postcopy() && !migration_in_incoming_postcopy() && !migration_incoming_postcopy_advised());
    CHECK(!migration_in_bg_snapshot() && !migration_thread_is_self() && !migration_has_all_channels());
    Error *error = NULL;
    CHECK(migration_is_blocked(&error) && error);
    error_free(error); error = NULL;
    CHECK(migrate_init(state, &error) == -ENOTSUP && error);
    error_free(error); error = NULL;
    qmp_migrate_pause(&error); CHECK(error); error_free(error); error = NULL;
    qmp_migrate_continue(MIGRATION_STATUS_NONE, &error); CHECK(error); error_free(error); error = NULL;
    qmp_migrate_cancel(&error); CHECK(!error);
    CHECK(state->state == MIGRATION_STATUS_NONE && received->state == MIGRATION_STATUS_NONE);

    /* Caller-owned blocker reasons survive registration and are cleared on
     * deletion; only-migratable transfers ownership on rejection. */
    for (unsigned turn = 0; turn < 64; turn++) {
        Error *reason = NULL;
        error_setg(&reason, "fixture blocker %u", turn);
        Error *saved = reason;
        CHECK(migrate_add_blocker(&reason, &error) == 0 && !error && reason == saved);
        migrate_del_blocker(&reason); CHECK(!reason);
    }
    only_migratable = true;
    Error *reason = NULL;
    error_setg(&reason, "restricted blocker");
    CHECK(migrate_add_blocker_normal(&reason, &error) == -EACCES && !reason && error);
    error_free(error); error = NULL;
    error_setg(&reason, "internal blocker");
    CHECK(migrate_add_blocker_internal(&reason, &error) == 0 && reason && !error);
    migrate_del_blocker(&reason); CHECK(!reason);
    error_setg(&reason, "all-mode blocker");
    CHECK(migrate_add_blocker_modes(&reason, &error, MIG_MODE_ALL) == -EACCES && !reason && error);
    error_free(error); error = NULL;
    only_migratable = false;
    NotifierWithReturn notify = {0};
    migration_add_notifier(&notify, notified);
    CHECK(notify.notify != NULL && notifications == 0);
    CHECK(migration_call_notifiers(state, MIG_EVENT_PRECOPY_SETUP, &error) == -ENOTSUP && error && notifications == 0);
    error_free(error); error = NULL;
    migration_remove_notifier(&notify); CHECK(!notify.notify);
    migration_remove_notifier(&notify); CHECK(!notify.notify);
    error_setg(&error, "first error");
    migrate_set_error(state, error); error_free(error); error = NULL;
    CHECK(migrate_has_error(state));
    error_setg(&error, "second error");
    migrate_set_error(state, error); error_free(error); error = NULL;
    CHECK(!strcmp(error_get_pretty(state->error), "first error"));
    CHECK(state->state == MIGRATION_STATUS_NONE && !notifications);
#ifdef LQEMU_RAM_EXCLUDED
    CHECK(ram_bytes_total() > 0);
    CHECK(ram_pagesize_summary() > 0);
    CHECK(!ram_bytes_remaining() && !ram_get_total_transferred_pages());
    CHECK(!ram_write_tracking_available() && !ram_write_tracking_compatible());
    CHECK(!cpu_throttle_active() && cpu_throttle_get_percentage() == 0);
    cpu_throttle_init(); cpu_throttle_stop(); cpu_throttle_dirty_sync_timer(false);
    CHECK(!cpu_throttle_active() && cpu_throttle_get_percentage() == 0);
    unsigned char bytes[32], expected[32];
    memset(bytes, 0x5a, sizeof(bytes)); memset(expected, 0x5a, sizeof(expected));
    qemu_guest_free_page_hint(bytes, sizeof(bytes));
    CHECK(!memcmp(bytes, expected, sizeof(bytes)));
    memset(expected + 8, 0, 16); ram_handle_zero(bytes + 8, 16);
    CHECK(!memcmp(bytes, expected, sizeof(bytes)));
    CHECK(xbzrle_cache_resize(1048576, &error) == -ENOTSUP && error);
    error_free(error); error = NULL;
    CHECK(ram_save_queue_pages("missing", 0, 4096, &error) == -ENOTSUP && error);
    error_free(error); error = NULL;
    CHECK(ram_discard_range("missing", 0, 4096) == -ENOTSUP);
    CHECK(precopy_notify(PRECOPY_NOTIFY_SETUP, &error) == -ENOTSUP && error);
    error_free(error); error = NULL;
    CHECK(ram_write_tracking_start() == -ENOTSUP);
    CHECK(ram_postcopy_incoming_init(received) == -ENOTSUP);
    CHECK(ram_load_postcopy(NULL, 0) == -ENOTSUP);
    CHECK(ramblock_recv_bitmap_send(NULL, "missing") == -ENOTSUP);
#endif
#ifdef LQEMU_POSTCOPY_EXCLUDED
    CHECK(postcopy_state_get() == POSTCOPY_INCOMING_NONE);
    CHECK(postcopy_state_set(POSTCOPY_INCOMING_NONE) == POSTCOPY_INCOMING_NONE);
    CHECK(!postcopy_ram_supported_by_host(received, &error) && error);
    error_free(error); error = NULL;
    CHECK(postcopy_ram_incoming_init(received) == -ENOTSUP);
    CHECK(postcopy_ram_incoming_setup(received) == -ENOTSUP);
    CHECK(postcopy_ram_incoming_cleanup(received) == 0);
    CHECK(postcopy_ram_prepare_discard(received) == -ENOTSUP);
    memset(bytes, 0x5a, sizeof(bytes)); memset(expected, 0x5a, sizeof(expected));
    CHECK(postcopy_place_page(received, bytes, expected, NULL) == -ENOTSUP);
    CHECK(!memcmp(bytes, expected, sizeof(bytes)));
    CHECK(postcopy_place_page_zero(received, bytes, NULL) == -ENOTSUP);
    CHECK(!memcmp(bytes, expected, sizeof(bytes)));
    CHECK(postcopy_request_shared_page(NULL, NULL, 0, 0) == -ENOTSUP);
    CHECK(postcopy_wake_shared(NULL, 0, NULL) == -ENOTSUP);
    CHECK(postcopy_notify_shared_wake(NULL, 0) == -ENOTSUP);
    CHECK(postcopy_preempt_establish_channel(state) == -ENOTSUP);
    postcopy_add_notifier(&notify);
    CHECK(postcopy_notify(POSTCOPY_NOTIFY_PROBE, &error) == -ENOTSUP && error && !notifications);
    error_free(error); error = NULL;
    postcopy_remove_notifier(&notify);
    CHECK(!postcopy_is_paused(MIGRATION_STATUS_POSTCOPY_PAUSED));
    CHECK(postcopy_state_get() == POSTCOPY_INCOMING_NONE && received->state == MIGRATION_STATUS_NONE);
#endif
#ifdef LQEMU_COLO_EXCLUDED
    CHECK(get_colo_mode() == COLO_MODE_NONE && !migration_in_colo_state() && !migration_incoming_in_colo_state());
    CHECK(failover_get_state() == FAILOVER_STATUS_NONE && !failover_request_is_active());
    CHECK(failover_set_state(FAILOVER_STATUS_NONE, FAILOVER_STATUS_NONE) == FAILOVER_STATUS_NONE);
    failover_request_active(&error); CHECK(error); error_free(error); error = NULL;
    COLOStatus *colo = qmp_query_colo_status(&error);
    CHECK(colo && !error && colo->mode == COLO_MODE_NONE && colo->last_mode == COLO_MODE_NONE && colo->reason == COLO_EXIT_REASON_NONE);
    qapi_free_COLOStatus(colo);
    qmp_x_colo_lost_heartbeat(&error); CHECK(error); error_free(error); error = NULL;
    qmp_xen_set_replication(true, true, false, false, &error); CHECK(error); error_free(error); error = NULL;
    CHECK(!qmp_query_xen_replication_status(&error) && error); error_free(error); error = NULL;
    qmp_xen_colo_do_checkpoint(&error); CHECK(error); error_free(error); error = NULL;
    bool previous_caps[MIGRATION_CAPABILITY__MAX] = {false}, requested_caps[MIGRATION_CAPABILITY__MAX] = {false};
    requested_caps[MIGRATION_CAPABILITY_X_COLO] = true;
    CHECK(!migrate_caps_check(previous_caps, requested_caps, &error) && error); error_free(error); error = NULL;
    requested_caps[MIGRATION_CAPABILITY_X_COLO] = false;
    requested_caps[MIGRATION_CAPABILITY_MULTIFD] = true;
    CHECK(!migrate_caps_check(previous_caps, requested_caps, &error) && error); error_free(error); error = NULL;
    CHECK(get_colo_mode() == COLO_MODE_NONE && failover_get_state() == FAILOVER_STATUS_NONE && !failover_request_is_active());
#endif
#ifdef LQEMU_REPLICATION_EXCLUDED
    CHECK(!object_class_by_name("colo-compare"));
    CHECK(!object_class_by_name("filter-rewriter"));
    CHECK(object_class_by_name("filter-buffer"));
    CHECK(object_class_by_name("filter-mirror"));
    CHECK(!bdrv_find_format("replication"));
    colo_compare_cleanup(); colo_compare_cleanup();
    CHECK(get_colo_mode() == COLO_MODE_NONE);
#endif
    fprintf(stdout, "inactive migration contracts: %u checks passed\n", checks);
    fprintf(stdout, "migration layout: outgoing=%zu incoming=%zu parameters=%zu status=%zu\n",
            sizeof(MigrationState), sizeof(MigrationIncomingState),
            offsetof(MigrationState, parameters), offsetof(MigrationIncomingState, state));
    fflush(stdout);
    qemu_system_shutdown_request(SHUTDOWN_CAUSE_HOST_QMP_QUIT);
    return qemu_default_main();
}
