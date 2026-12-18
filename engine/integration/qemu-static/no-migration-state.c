/* Inactive migration compatibility state for the MCU library profile.
 * No migration workers, incoming transports, page-request queues or threads.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qapi/qapi-commands-migration.h"
#include "qemu/module.h"
#include "qemu/error-report.h"
#include "migration/blocker.h"
#include "migration/colo.h"
#include "migration/misc.h"
#include "migration/migration.h"
#include "migration/options.h"
#include "migration/ram.h"
#include "sysemu/cpu-throttle.h"
#include "sysemu/sysemu.h"

static MigrationState *outgoing;
static MigrationIncomingState *incoming;

static void unavailable(Error **errp)
{
    error_setg(errp, "Migration is unavailable in the LQEMU MCU library profile");
}
static G_NORETURN void unexpected_worker(void)
{
    error_report("LQEMU: excluded migration worker boundary reached");
    abort();
}

static void state_init(Object *object)
{
    MigrationState *state = MIGRATION_OBJ(object);
    migrate_params_init(&state->parameters);
    state->state = MIGRATION_STATUS_NONE;
    state->mbps = state->pages_per_second = -1;
    qemu_mutex_init(&state->error_mutex);
    qemu_mutex_init(&state->qemu_file_lock);
}
static void state_finalize(Object *object)
{
    MigrationState *state = MIGRATION_OBJ(object);
    error_free(state->error);
    qemu_mutex_destroy(&state->qemu_file_lock);
    qemu_mutex_destroy(&state->error_mutex);
}
static void state_class(ObjectClass *klass, void *data)
{
    DeviceClass *device = DEVICE_CLASS(klass);
    device->user_creatable = false;
    device_class_set_props(device, migration_properties);
}
static const TypeInfo inactive_type = {
    .name = TYPE_MIGRATION, .parent = TYPE_DEVICE,
    .instance_size = sizeof(MigrationState), .class_size = sizeof(MigrationClass),
    .instance_init = state_init, .instance_finalize = state_finalize,
    .class_init = state_class,
};
static void register_inactive_type(void) { type_register_static(&inactive_type); }
type_init(register_inactive_type);

void migration_object_init(void)
{
    assert(!outgoing && !incoming);
    outgoing = MIGRATION_OBJ(object_new(TYPE_MIGRATION));
    incoming = g_new0(MigrationIncomingState, 1);
    incoming->state = MIGRATION_STATUS_NONE;
    incoming->exit_on_error = true;
    /* Initialize the profile's compatibility boundaries; these allocate no
     * RAM migration state or throttle timers in the composed MCU profile. */
    ram_mig_init();
    cpu_throttle_init();
    bool disabled[MIGRATION_CAPABILITY__MAX] = { false };
    if (!migrate_params_check(&outgoing->parameters, &error_fatal) ||
        !migrate_caps_check(disabled, outgoing->capabilities, &error_fatal)) {
        abort();
    }
}
MigrationState *migrate_get_current(void) { assert(outgoing); return outgoing; }
MigrationIncomingState *migration_incoming_get_current(void) { assert(incoming); return incoming; }
void migration_shutdown(void)
{
    g_clear_pointer(&incoming, g_free);
    if (outgoing) { object_unref(OBJECT(outgoing)); outgoing = NULL; }
}
void migration_incoming_state_destroy(void) { /* No incoming resources exist. */ }
void migration_incoming_transport_cleanup(MigrationIncomingState *state) { }
void migration_cancel(const Error *error) { /* No operation can have started. */ }

MigrationInfo *qmp_query_migrate(Error **errp) { return g_new0(MigrationInfo, 1); }
void qmp_migrate(const char *uri, bool has_channels, MigrationChannelList *channels,
                 bool has_detach, bool detach, bool has_resume, bool resume, Error **errp)
{ unavailable(errp); }
void qmp_migrate_incoming(const char *uri, bool has_channels, MigrationChannelList *channels,
                          bool has_exit_on_error, bool exit_on_error, Error **errp)
{ unavailable(errp); }
void qmp_migrate_recover(const char *uri, Error **errp) { unavailable(errp); }
void qmp_migrate_start_postcopy(Error **errp) { unavailable(errp); }
void qmp_migrate_pause(Error **errp) { unavailable(errp); }
void qmp_migrate_continue(MigrationStatus state, Error **errp) { unavailable(errp); }
void qmp_migrate_cancel(Error **errp) { /* Cancellation of the inactive state succeeds. */ }
bool migrate_uri_parse(const char *uri, MigrationChannel **channel, Error **errp)
{ unavailable(errp); return false; }
int migrate_init(MigrationState *state, Error **errp) { unavailable(errp); return -ENOTSUP; }
bool migration_is_blocked(Error **errp) { unavailable(errp); return true; }

/* Inactive-state queries must never enable alternate CPU/memory policies. */
bool migration_is_running(void) { return false; }
bool migration_is_active(void) { return false; }
bool migration_is_device(void) { return false; }
bool migration_thread_is_self(void) { return false; }
bool migration_in_postcopy(void) { return false; }
bool migration_in_incoming_postcopy(void) { return false; }
bool migration_incoming_postcopy_advised(void) { return false; }
bool migration_in_bg_snapshot(void) { return false; }
bool migration_postcopy_is_alive(MigrationStatus state) { return false; }
bool migration_has_failed(MigrationState *state) { return false; }
bool migrate_mode_is_cpr(MigrationState *state) { return false; }
bool migration_has_all_channels(void) { return false; }
bool migration_incoming_colo_enabled(void) { return false; }
void migration_incoming_disable_colo(void) { }
int migration_incoming_enable_colo(void) { return -ENOTSUP; }

void migrate_set_error(MigrationState *state, const Error *error)
{
    qemu_mutex_lock(&state->error_mutex);
    if (!state->error && error) { state->error = error_copy(error); }
    qemu_mutex_unlock(&state->error_mutex);
}
bool migrate_has_error(MigrationState *state)
{
    qemu_mutex_lock(&state->error_mutex);
    bool result = state->error != NULL;
    qemu_mutex_unlock(&state->error_mutex);
    return result;
}

/* Migration is permanently unavailable, so blocker registration need not
 * allocate a second list. Ownership stays with the caller until deletion.
 * Preserve -only-migratable rejection and error ownership on failure. */
static int accept_blocker(Error **reason, Error **errp, bool normal)
{
    if (normal && only_migratable) {
        error_propagate(errp, *reason);
        *reason = NULL;
        return -EACCES;
    }
    return 0;
}
int migrate_add_blocker(Error **reason, Error **errp) { return accept_blocker(reason, errp, true); }
int migrate_add_blocker_normal(Error **reason, Error **errp) { return accept_blocker(reason, errp, true); }
int migrate_add_blocker_internal(Error **reason, Error **errp) { return accept_blocker(reason, errp, false); }
int migrate_add_blocker_modes(Error **reason, Error **errp, MigMode mode, ...)
{
    bool normal = false;
    va_list modes;
    va_start(modes, mode);
    while (mode != -1) {
        if (mode == MIG_MODE_ALL) { normal = true; break; }
        assert(mode >= 0 && mode < MIG_MODE__MAX);
        normal |= mode == MIG_MODE_NORMAL;
        mode = va_arg(modes, int);
    }
    va_end(modes);
    return accept_blocker(reason, errp, normal);
}
void migrate_del_blocker(Error **reason) { error_free(*reason); *reason = NULL; }
void migration_add_notifier_mode(NotifierWithReturn *notify, MigrationNotifyFunc callback, MigMode mode)
{
    assert(mode >= 0 && mode < MIG_MODE__MAX);
    /* Retain dormant registration without allocating migration event lists. */
    notify->notify = (NotifierWithReturnFunc)callback;
}
void migration_add_notifier(NotifierWithReturn *notify, MigrationNotifyFunc callback)
{ migration_add_notifier_mode(notify, callback, MIG_MODE_NORMAL); }
void migration_remove_notifier(NotifierWithReturn *notify) { notify->notify = NULL; }
int migration_call_notifiers(MigrationState *state, MigrationEventType type, Error **errp)
{ unavailable(errp); return -ENOTSUP; }

/* These boundaries are only legal inside an active migration. Fail closed
 * instead of fabricating progress, page delivery or successful scheduling. */
void migrate_set_state(MigrationStatus *state, MigrationStatus old, MigrationStatus next) { unexpected_worker(); }
void migrate_fd_connect(MigrationState *state, Error *error) { unexpected_worker(); }
void migration_fd_process_incoming(QEMUFile *file) { unexpected_worker(); }
void migration_ioc_process_incoming(QIOChannel *channel, Error **errp) { unavailable(errp); }
void migration_incoming_process(void) { unexpected_worker(); }
void migrate_add_address(SocketAddress *address) { unexpected_worker(); }
void migration_bh_schedule(QEMUBHFunc *callback, void *opaque) { unexpected_worker(); }
void migration_file_set_error(int result, Error *error) { unexpected_worker(); }
void migration_make_urgent_request(void) { unexpected_worker(); }
void migration_consume_urgent_request(void) { unexpected_worker(); }
bool migration_rate_limit(void) { unexpected_worker(); }
int migration_rp_wait(MigrationState *state) { return -ENOTSUP; }
void migration_rp_kick(MigrationState *state) { unexpected_worker(); }
void migrate_send_rp_shut(MigrationIncomingState *state, uint32_t value) { unexpected_worker(); }
void migrate_send_rp_pong(MigrationIncomingState *state, uint32_t value) { unexpected_worker(); }
void migrate_send_rp_recv_bitmap(MigrationIncomingState *state, char *name) { unexpected_worker(); }
void migrate_send_rp_resume_ack(MigrationIncomingState *state, uint32_t value) { unexpected_worker(); }
int migrate_send_rp_switchover_ack(MigrationIncomingState *state) { return -ENOTSUP; }
int migrate_send_rp_req_pages(MigrationIncomingState *state, RAMBlock *block, ram_addr_t start, uint64_t address)
{ return -ENOTSUP; }
int migrate_send_rp_message_req_pages(MigrationIncomingState *state, RAMBlock *block, ram_addr_t start)
{ return -ENOTSUP; }
