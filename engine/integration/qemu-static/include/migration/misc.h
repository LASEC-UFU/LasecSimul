/* MCU compatibility boundaries for inactive migration and VMState consumers.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_MIGRATION_MISC_H
#define LQEMU_MIGRATION_MISC_H
#include "qemu/typedefs.h"
#include "qemu/notify.h"
#include "qapi/qapi-types-migration.h"
#include "qapi/qapi-types-net.h"
#include "migration/client-options.h"

typedef enum PrecopyNotifyReason {
    PRECOPY_NOTIFY_SETUP = 0, PRECOPY_NOTIFY_BEFORE_BITMAP_SYNC = 1,
    PRECOPY_NOTIFY_AFTER_BITMAP_SYNC = 2, PRECOPY_NOTIFY_COMPLETE = 3,
    PRECOPY_NOTIFY_CLEANUP = 4, PRECOPY_NOTIFY_MAX = 5
} PrecopyNotifyReason;
typedef struct PrecopyNotifyData { PrecopyNotifyReason reason; } PrecopyNotifyData;
typedef enum MigrationEventType {
    MIG_EVENT_PRECOPY_SETUP = 0, MIG_EVENT_PRECOPY_DONE = 1,
    MIG_EVENT_PRECOPY_FAILED = 2, MIG_EVENT_MAX = 3
} MigrationEventType;
typedef struct MigrationEvent { MigrationEventType type; } MigrationEvent;
typedef int (*MigrationNotifyFunc)(NotifierWithReturn *, MigrationEvent *, Error **);

void precopy_infrastructure_init(void);
void precopy_add_notifier(NotifierWithReturn *);
void precopy_remove_notifier(NotifierWithReturn *);
int precopy_notify(PrecopyNotifyReason, Error **);
void qemu_guest_free_page_hint(void *, size_t);
bool migrate_ram_is_ignored(RAMBlock *);
AnnounceParameters *migrate_announce_params(void);
void dump_vmstate_json_to_file(FILE *);
void migration_object_init(void);
void migration_shutdown(void);
bool migration_is_active(void);
bool migration_is_device(void);
bool migration_is_running(void);
bool migration_thread_is_self(void);
void migration_add_notifier(NotifierWithReturn *, MigrationNotifyFunc);
void migration_add_notifier_mode(NotifierWithReturn *, MigrationNotifyFunc, MigMode);
void migration_remove_notifier(NotifierWithReturn *);
void migration_file_set_error(int, Error *);
bool migration_in_incoming_postcopy(void);
bool migration_incoming_postcopy_advised(void);
bool migration_in_bg_snapshot(void);
#endif
