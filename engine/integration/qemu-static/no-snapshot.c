/* Snapshot persistence is excluded from the MCU library profile.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "migration/snapshot.h"
#include "qapi/qapi-commands-migration.h"
#include "qapi/error.h"
static void no_snapshot(Error **errp)
{
    error_setg(errp, "Snapshots are unavailable in the LQEMU MCU library profile");
}
bool save_snapshot(const char *name, bool overwrite, const char *state, bool has_devices, strList *devices, Error **errp)
{ no_snapshot(errp); return false; }
bool load_snapshot(const char *name, const char *state, bool has_devices, strList *devices, Error **errp)
{ no_snapshot(errp); return false; }
bool delete_snapshot(const char *name, bool has_devices, strList *devices, Error **errp)
{ no_snapshot(errp); return false; }
void load_snapshot_resume(RunState state) { abort(); }
void qmp_snapshot_save(const char *job, const char *tag, const char *state, strList *devices, Error **errp)
{ no_snapshot(errp); }
void qmp_snapshot_load(const char *job, const char *tag, const char *state, strList *devices, Error **errp)
{ no_snapshot(errp); }
void qmp_snapshot_delete(const char *job, const char *tag, strList *devices, Error **errp)
{ no_snapshot(errp); }
void qmp_xen_save_devices_state(const char *filename, bool has_live, bool live, Error **errp)
{ no_snapshot(errp); }
void qmp_xen_load_devices_state(const char *filename, Error **errp)
{ no_snapshot(errp); }
