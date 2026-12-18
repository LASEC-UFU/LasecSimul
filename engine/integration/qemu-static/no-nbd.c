/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The MCU library has no network block transport or server resources. */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qapi/qapi-commands-block-export.h"

static void unavailable(Error **errp)
{
    error_setg(errp, "NBD is unavailable in the LQEMU MCU library profile");
}

void qmp_nbd_server_start(SocketAddressLegacy *addr, const char *tls_creds,
                          const char *tls_authz, bool has_max_connections,
                          uint32_t max_connections, Error **errp)
{
    unavailable(errp);
}

void qmp_nbd_server_add(NbdServerAddOptions *arg, Error **errp)
{
    unavailable(errp);
}

void qmp_nbd_server_remove(const char *name, bool has_mode,
                           BlockExportRemoveMode mode, Error **errp)
{
    unavailable(errp);
}

void qmp_nbd_server_stop(Error **errp)
{
    unavailable(errp);
}
