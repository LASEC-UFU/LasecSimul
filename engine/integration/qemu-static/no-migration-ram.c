/* RAM migration, cache codecs and migration CPU throttling are excluded.
 * Normal RAM storage, TLB/code tracking and physical memory remain external.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/error-report.h"
#include "migration/migration.h"
#include "migration/options.h"
#include "migration/ram.h"
#include "exec/ramblock.h"
#include "sysemu/cpu-throttle.h"
#undef qemu_ram_foreach_block

XBZRLECacheStats xbzrle_counters;
static G_NORETURN void unexpected_worker(void)
{
    error_report("LQEMU: excluded RAM migration worker boundary reached");
    abort();
}
static int unavailable(Error **errp)
{
    error_setg(errp, "RAM migration is unavailable in the LQEMU MCU library profile");
    return -ENOTSUP;
}
void ram_mig_init(void) { /* No RAM VMState handler or migration state. */ }
void precopy_infrastructure_init(void) { }
void precopy_add_notifier(NotifierWithReturn *notify) { /* Dormant, no events. */ }
void precopy_remove_notifier(NotifierWithReturn *notify) { }
int precopy_notify(PrecopyNotifyReason reason, Error **errp) { return unavailable(errp); }
void qemu_guest_free_page_hint(void *address, size_t length) { /* Inactive migration ignores hints. */ }

bool migrate_ram_is_ignored(RAMBlock *block)
{
    if (!qemu_ram_is_migratable(block)) { return true; }
    return migrate_ignore_shared() && qemu_ram_is_shared(block) && qemu_ram_is_named_file(block);
}
typedef struct RamVisit { RAMBlockIterFunc *visit; void *opaque; } RamVisit;
static int visit_ram(RAMBlock *block, void *opaque)
{
    RamVisit *request = opaque;
    if (migrate_ram_is_ignored(block)) { return 0; }
    return request->visit(block, request->opaque);
}
int foreach_not_ignored_block(RAMBlockIterFunc visit, void *opaque)
{
    RamVisit request = { visit, opaque };
    return qemu_ram_foreach_block(visit_ram, &request);
}
static int add_size(RAMBlock *block, void *opaque)
{ *(uint64_t *)opaque += block->used_length; return 0; }
static int add_page_size(RAMBlock *block, void *opaque)
{ *(uint64_t *)opaque |= qemu_ram_pagesize(block); return 0; }
uint64_t ram_bytes_total(void)
{ uint64_t total = 0; foreach_not_ignored_block(add_size, &total); return total; }
uint64_t ram_pagesize_summary(void)
{ uint64_t sizes = 0; foreach_not_ignored_block(add_page_size, &sizes); return sizes; }
uint64_t ram_bytes_remaining(void) { return 0; }
uint64_t ram_get_total_transferred_pages(void) { return 0; }
int xbzrle_cache_resize(uint64_t bytes, Error **errp) { return unavailable(errp); }
void ram_handle_zero(void *host, uint64_t bytes) { memset(host, 0, bytes); }
int ram_save_queue_pages(const char *name, ram_addr_t offset, ram_addr_t length, Error **errp)
{ return unavailable(errp); }
int ram_postcopy_incoming_init(MigrationIncomingState *state) { return -ENOTSUP; }
int ram_load_postcopy(QEMUFile *file, int channel) { return -ENOTSUP; }
int ram_discard_range(const char *name, uint64_t start, size_t length) { return -ENOTSUP; }
bool ram_dirty_bitmap_reload(MigrationState *state, RAMBlock *block, Error **errp)
{ unavailable(errp); return false; }
int64_t ramblock_recv_bitmap_send(QEMUFile *file, const char *name) { return -ENOTSUP; }
int ramblock_recv_bitmap_test(RAMBlock *block, void *address) { return 0; }
bool ramblock_recv_bitmap_test_byte_offset(RAMBlock *block, uint64_t offset) { return false; }
bool ramblock_page_is_discarded(RAMBlock *block, ram_addr_t start) { unexpected_worker(); }
void ramblock_recv_bitmap_set(RAMBlock *block, void *address) { unexpected_worker(); }
void ramblock_recv_bitmap_set_range(RAMBlock *block, void *address, size_t count) { unexpected_worker(); }
void ramblock_recv_bitmap_set_offset(RAMBlock *block, uint64_t offset) { unexpected_worker(); }
void ramblock_set_file_bmap_atomic(RAMBlock *block, ram_addr_t offset, bool set) { unexpected_worker(); }
void ram_transferred_add(uint64_t bytes) { unexpected_worker(); }
void ram_release_page(const char *name, uint64_t offset) { unexpected_worker(); }
void ram_postcopy_migrated_memory_release(MigrationState *state) { unexpected_worker(); }
void ram_postcopy_send_discard_bitmap(MigrationState *state) { unexpected_worker(); }
void migration_bitmap_sync_precopy(bool last) { unexpected_worker(); }
void mig_throttle_counter_reset(void) { }
void postcopy_preempt_shutdown_file(MigrationState *state)
{ if (state->postcopy_qemufile_src) { unexpected_worker(); } }
int colo_init_ram_cache(void) { return -ENOTSUP; }
void colo_flush_ram_cache(void) { unexpected_worker(); }
void colo_release_ram_cache(void) { }
void colo_incoming_start_dirty_log(void) { unexpected_worker(); }
void colo_record_bitmap(RAMBlock *block, ram_addr_t *normal, uint32_t pages) { unexpected_worker(); }
bool ram_write_tracking_available(void) { return false; }
bool ram_write_tracking_compatible(void) { return false; }
void ram_write_tracking_prepare(void) { unexpected_worker(); }
int ram_write_tracking_start(void) { return -ENOTSUP; }
void ram_write_tracking_stop(void) { }

void cpu_throttle_init(void) { /* No timers. */ }
void cpu_throttle_stop(void) { }
bool cpu_throttle_active(void) { return false; }
int cpu_throttle_get_percentage(void) { return 0; }
void cpu_throttle_set(int percentage) { unexpected_worker(); }
void cpu_throttle_dirty_sync_timer_tick(void *opaque) { unexpected_worker(); }
void cpu_throttle_dirty_sync_timer(bool enable) { if (enable) { unexpected_worker(); } }
