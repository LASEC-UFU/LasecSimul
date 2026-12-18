/* Explicitly excluded migration transports in the MCU library profile.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "migration/exec.h"
#include "migration/fd.h"
#include "migration/socket.h"
#include "migration/file.h"
#include "migration/tls.h"
#include "migration/channel.h"

static void unavailable(Error **errp)
{
    error_setg(errp, "Migration is unavailable in the LQEMU MCU library profile");
}
const char *exec_get_cmd_path(void)
{
    /* No shell is ever launched in this profile. The retained URI parser can
     * still build its argument list before the transport reports an error. */
    return "";
}
void exec_start_incoming_migration(strList *command, Error **errp) { unavailable(errp); }
void exec_start_outgoing_migration(MigrationState *s, strList *command, Error **errp) { unavailable(errp); }
void fd_start_incoming_migration(const char *fd, Error **errp) { unavailable(errp); }
void fd_start_outgoing_migration(MigrationState *s, const char *fd, Error **errp) { unavailable(errp); }
void socket_start_incoming_migration(SocketAddress *address, Error **errp) { unavailable(errp); }
void socket_start_outgoing_migration(MigrationState *s, SocketAddress *address, Error **errp) { unavailable(errp); }
void socket_cleanup_outgoing_migration(void) { }
void socket_send_channel_create(QIOTaskFunc callback, void *data)
{
    /* Cannot be reached after the migration entry-point rejection. A late
     * worker reaching it is a lifecycle error, never a fake successful task. */
    abort();
}
void file_start_incoming_migration(FileMigrationArgs *args, Error **errp) { unavailable(errp); }
void file_start_outgoing_migration(MigrationState *s, FileMigrationArgs *args, Error **errp) { unavailable(errp); }
int file_parse_offset(char *text, uint64_t *offset, Error **errp) { unavailable(errp); return -1; }
void file_cleanup_outgoing_migration(void) { }
bool file_send_channel_create(gpointer data, Error **errp) { unavailable(errp); return false; }
int file_write_ramblock_iov(QIOChannel *ioc, const struct iovec *iov, int count, MultiFDPages_t *pages, Error **errp)
{
    unavailable(errp); return -1;
}
int multifd_file_recv_data(MultiFDRecvParams *p, Error **errp) { unavailable(errp); return -1; }
void migration_tls_channel_process_incoming(MigrationState *s, QIOChannel *ioc, Error **errp) { unavailable(errp); }
QIOChannelTLS *migration_tls_client_create(QIOChannel *ioc, const char *host, Error **errp) { unavailable(errp); return NULL; }
void migration_tls_channel_connect(MigrationState *s, QIOChannel *ioc, const char *host, Error **errp) { unavailable(errp); }
bool migrate_channel_requires_tls_upgrade(QIOChannel *ioc)
{
    /* No live migration channel can legitimately reach this query. */
    abort();
}
void migration_channel_process_incoming(QIOChannel *ioc) { abort(); }
void migration_channel_connect(MigrationState *s, QIOChannel *ioc, const char *host, Error *error) { abort(); }
int migration_channel_read_peek(QIOChannel *ioc, const char *data, const size_t count, Error **errp)
{
    unavailable(errp); return -1;
}
