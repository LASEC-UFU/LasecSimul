/* Private MCU compatibility model for inactive migration.
 * This layout is independent of the upstream migration worker state.
 * Recompile every consumer; it is not binary-compatible with that layout.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_INACTIVE_MIGRATION_H
#define LQEMU_INACTIVE_MIGRATION_H
#include "exec/cpu-common.h"
#include "hw/qdev-core.h"
#include "qapi/qapi-types-migration.h"
#include "qapi/qmp/json-writer.h"
#include "qemu/thread.h"
#include "qemu/coroutine.h"
#include "io/channel.h"
#include "net/announce.h"
#include "sysemu/runstate.h"
#include "migration/postcopy-ram.h"
#include "migration/misc.h"

#define TYPE_MIGRATION "migration"
#define MIGRATION_THREAD_DIRTY_RATE "lqemu/dirty-rate"
#define MIGRATION_THREAD_DST_LISTEN "lqemu/disabled-listen"
#define MIGRATION_RESUME_ACK_VALUE 1
#define CLEAR_BITMAP_SHIFT_MIN 6
#define CLEAR_BITMAP_SHIFT_DEFAULT 18
#define CLEAR_BITMAP_SHIFT_MAX 31

typedef struct MigrationClass { DeviceClass parent_class; } MigrationClass;
DECLARE_OBJ_CHECKERS(MigrationState, MigrationClass, MIGRATION_OBJ, TYPE_MIGRATION)

/* QOM configuration and diagnostics are live. No worker/return-path state. */
struct MigrationState {
    DeviceState parent_obj;
    MigrationParameters parameters;
    bool capabilities[MIGRATION_CAPABILITY__MAX];
    Error *error;
    QemuMutex error_mutex;
    QemuMutex qemu_file_lock;
    MigrationStatus state;
    bool store_global_state;
    bool send_configuration;
    bool send_section_footer;
    bool multifd_flush_after_each_section;
    bool preempt_pre_7_2;
    bool rdma_migration;
    bool migration_thread_running;
    uint8_t clear_bitmap_shift;
    double mbps;
    double pages_per_second;
    JSONWriter *vmdesc;
    QEMUFile *to_dst_file;
    QEMUFile *postcopy_qemufile_src;
};

/* Legacy stream code still indexes these markers before calling a rejected
 * postcopy boundary. They are not page buffers and are never allocated. */
typedef struct LqInactivePostcopyPage { uint8_t reserved; } PostcopyTmpPage;

/* State/status are live. The remaining members only allow retained VMState
 * stream code to compile; this profile never activates that incoming path.
 * In particular its thread/synchronization members are not initialized. */
struct MigrationIncomingState {
    MigrationStatus state;
    bool exit_on_error;
    QEMUFile *from_src_file;
    QEMUFile *to_src_file;
    QEMUFile *postcopy_qemufile_dst;
    void *transport_data;
    GTree *page_requested;
    GArray *postcopy_remote_fds;
    unsigned int postcopy_channels;
    unsigned int switchover_ack_pending_num;
    RAMBlock *last_rb;
    PostcopyTmpPage *postcopy_tmp_pages;
    AnnounceTimer announce_timer;
    QemuEvent main_thread_load_event;
    QemuMutex rp_mutex;
    QemuMutex page_request_mutex;
    QemuMutex postcopy_prio_thread_mutex;
    QemuSemaphore postcopy_pause_sem_dst;
    QemuSemaphore postcopy_pause_sem_fault;
    QemuSemaphore postcopy_pause_sem_fast_load;
    QemuSemaphore postcopy_qemufile_dst_done;
    QemuSemaphore thread_sync_sem;
    QemuThread listen_thread;
    bool have_listen_thread;
};

MigrationState *migrate_get_current(void);
MigrationIncomingState *migration_incoming_get_current(void);
void migration_incoming_state_destroy(void);
void migration_incoming_transport_cleanup(MigrationIncomingState *);
void fill_destination_postcopy_migration_info(MigrationInfo *);
void migrate_set_state(MigrationStatus *, MigrationStatus previous, MigrationStatus next);
void migrate_set_error(MigrationState *, const Error *);
bool migrate_has_error(MigrationState *);
void migrate_fd_connect(MigrationState *, Error *);
void migration_fd_process_incoming(QEMUFile *);
void migration_ioc_process_incoming(QIOChannel *, Error **);
void migration_incoming_process(void);
bool migration_has_all_channels(void);
int migration_call_notifiers(MigrationState *, MigrationEventType, Error **);
int migrate_init(MigrationState *, Error **);
bool migration_is_blocked(Error **);
bool migration_in_postcopy(void);
bool migration_postcopy_is_alive(MigrationStatus);
bool migration_has_failed(MigrationState *);
bool migrate_mode_is_cpr(MigrationState *);
uint64_t ram_get_total_transferred_pages(void);
void migrate_send_rp_shut(MigrationIncomingState *, uint32_t);
void migrate_send_rp_pong(MigrationIncomingState *, uint32_t);
int migrate_send_rp_req_pages(MigrationIncomingState *, RAMBlock *, ram_addr_t, uint64_t);
int migrate_send_rp_message_req_pages(MigrationIncomingState *, RAMBlock *, ram_addr_t);
void migrate_send_rp_recv_bitmap(MigrationIncomingState *, char *);
void migrate_send_rp_resume_ack(MigrationIncomingState *, uint32_t);
int migrate_send_rp_switchover_ack(MigrationIncomingState *);
void dirty_bitmap_mig_before_vm_start(void);
void dirty_bitmap_mig_cancel_outgoing(void);
void dirty_bitmap_mig_cancel_incoming(void);
void dirty_bitmap_mig_init(void);
bool check_dirty_bitmap_mig_alias_map(const BitmapMigrationNodeAliasList *, Error **);
void migrate_add_address(SocketAddress *);
bool migrate_uri_parse(const char *, MigrationChannel **, Error **);
int foreach_not_ignored_block(RAMBlockIterFunc, void *);
void migration_make_urgent_request(void);
void migration_consume_urgent_request(void);
bool migration_rate_limit(void);
void migration_bh_schedule(QEMUBHFunc *, void *);
void migration_cancel(const Error *);
void migration_populate_vfio_info(MigrationInfo *);
void migration_reset_vfio_bytes_transferred(void);
void postcopy_temp_page_reset(PostcopyTmpPage *);
int migration_rp_wait(MigrationState *);
void migration_rp_kick(MigrationState *);
void migration_bitmap_sync_precopy(bool);
#endif
