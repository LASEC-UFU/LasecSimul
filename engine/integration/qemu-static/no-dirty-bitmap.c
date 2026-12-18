/* No block bitmap migration state exists in the MCU profile.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qapi/qapi-types-migration.h"

void dirty_bitmap_mig_init(void);
void dirty_bitmap_mig_before_vm_start(void);
void dirty_bitmap_mig_cancel_outgoing(void);
void dirty_bitmap_mig_cancel_incoming(void);
bool check_dirty_bitmap_mig_alias_map(const BitmapMigrationNodeAliasList *, Error **);

/* There is deliberately no VMState handler, mutex, bitmap traversal, file
 * access or retained per-instance state to initialize, resume or cancel. */
void dirty_bitmap_mig_init(void) { }
void dirty_bitmap_mig_before_vm_start(void) { }
void dirty_bitmap_mig_cancel_outgoing(void) { }
void dirty_bitmap_mig_cancel_incoming(void) { }
bool check_dirty_bitmap_mig_alias_map(const BitmapMigrationNodeAliasList *mapping, Error **errp)
{
    if (!mapping) return true;
    error_setg(errp, "Dirty bitmap migration is unavailable in the LQEMU MCU library profile");
    return false;
}
