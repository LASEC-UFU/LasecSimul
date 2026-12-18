/* Postcopy is unavailable: no faults, channels, page placement or workers.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/error-report.h"
#include "migration/migration.h"
#include "migration/postcopy-ram.h"
#include "migration/migration-stats.h"

/* Worker symbol retained for the old RAM declaration boundary. */
void *postcopy_preempt_thread(void *opaque);

static int unavailable(Error **errp)
{
    error_setg(errp, "Postcopy is unavailable in the LQEMU MCU library profile");
    return -ENOTSUP;
}
static G_NORETURN void unexpected_worker(void)
{
    error_report("LQEMU: excluded postcopy worker boundary reached");
    abort();
}
void postcopy_infrastructure_init(void) { }
void postcopy_add_notifier(NotifierWithReturn *notify) { /* Dormant. */ }
void postcopy_remove_notifier(NotifierWithReturn *notify) { }
int postcopy_notify(enum PostcopyNotifyReason reason, Error **errp) { return unavailable(errp); }
bool postcopy_ram_supported_by_host(MigrationIncomingState *state, Error **errp)
{ unavailable(errp); return false; }
int postcopy_ram_incoming_init(MigrationIncomingState *state) { return -ENOTSUP; }
int postcopy_ram_incoming_setup(MigrationIncomingState *state) { return -ENOTSUP; }
int postcopy_ram_incoming_cleanup(MigrationIncomingState *state) { return 0; }
int postcopy_ram_prepare_discard(MigrationIncomingState *state) { return -ENOTSUP; }
PostcopyState postcopy_state_get(void) { return POSTCOPY_INCOMING_NONE; }
PostcopyState postcopy_state_set(PostcopyState state)
{
    if (state != POSTCOPY_INCOMING_NONE) { unexpected_worker(); }
    return POSTCOPY_INCOMING_NONE;
}
bool postcopy_is_paused(MigrationStatus status) { return false; }
int postcopy_place_page(MigrationIncomingState *state, void *host, void *from, RAMBlock *block)
{ return -ENOTSUP; }
int postcopy_place_page_zero(MigrationIncomingState *state, void *host, RAMBlock *block)
{ return -ENOTSUP; }
int postcopy_request_shared_page(struct PostCopyFD *fd, RAMBlock *block, uint64_t address, uint64_t offset)
{ return -ENOTSUP; }
int postcopy_wake_shared(struct PostCopyFD *fd, uint64_t address, RAMBlock *block)
{ return -ENOTSUP; }
int postcopy_notify_shared_wake(RAMBlock *block, uint64_t offset) { return -ENOTSUP; }
void postcopy_unregister_shared_ufd(struct PostCopyFD *fd) { }
void postcopy_register_shared_ufd(struct PostCopyFD *fd) { unexpected_worker(); }
void fill_destination_postcopy_migration_info(MigrationInfo *info) { /* No active destination data. */ }
void postcopy_thread_create(MigrationIncomingState *state, QemuThread *thread, const char *name,
                            void *(*function)(void *), int joinable) { unexpected_worker(); }
void postcopy_fault_thread_notify(MigrationIncomingState *state) { unexpected_worker(); }
void postcopy_discard_send_init(MigrationState *state, const char *name) { unexpected_worker(); }
void postcopy_discard_send_range(MigrationState *state, unsigned long start, unsigned long count) { unexpected_worker(); }
void postcopy_discard_send_finish(MigrationState *state) { unexpected_worker(); }
void postcopy_temp_page_reset(PostcopyTmpPage *page) { unexpected_worker(); }
void postcopy_preempt_new_channel(MigrationIncomingState *state, QEMUFile *file) { unexpected_worker(); }
void postcopy_preempt_setup(MigrationState *state) { unexpected_worker(); }
int postcopy_preempt_establish_channel(MigrationState *state) { return -ENOTSUP; }
void *postcopy_preempt_thread(void *opaque) { unexpected_worker(); }
