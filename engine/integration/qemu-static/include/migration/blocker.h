/* Inactive migration blocker ownership boundaries.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_MIGRATION_BLOCKER_H
#define LQEMU_MIGRATION_BLOCKER_H
#include "qemu/typedefs.h"
#include "qapi/qapi-types-migration.h"
#define MIG_MODE_ALL MIG_MODE__MAX
/* Successful registration retains caller-owned error until deletion;
 * rejection transfers it to errp and clears the caller's pointer. */
int migrate_add_blocker(Error **reason, Error **errp);
int migrate_add_blocker_normal(Error **reason, Error **errp);
int migrate_add_blocker_internal(Error **reason, Error **errp);
int migrate_add_blocker_modes(Error **reason, Error **errp, MigMode first, ...);
void migrate_del_blocker(Error **reason);
#endif
