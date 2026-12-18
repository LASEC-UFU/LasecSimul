/* Remote display administration is outside the MCU library profile.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qapi/qapi-commands-ui.h"
#include "monitor/qmp-helpers.h"

static void unavailable(Error **errp)
{
    error_setg(errp, "Display control is unavailable in the LQEMU MCU library profile");
}
void qmp_set_password(SetPasswordOptions *arg, Error **errp)
{ unavailable(errp); }
void qmp_expire_password(ExpirePasswordOptions *arg, Error **errp)
{ unavailable(errp); }
void qmp_display_reload(DisplayReloadOptions *arg, Error **errp)
{ unavailable(errp); }
void qmp_display_update(DisplayUpdateOptions *arg, Error **errp)
{ unavailable(errp); }
void qmp_client_migrate_info(const char *protocol, const char *hostname,
                             bool has_port, int64_t port, bool has_tls_port,
                             int64_t tls_port, const char *cert_subject, Error **errp)
{ unavailable(errp); }
bool qmp_add_client_spice(int fd, bool has_skipauth, bool skipauth,
                          bool has_tls, bool tls, Error **errp)
{ unavailable(errp); return false; }
#ifdef CONFIG_VNC
void qmp_change_vnc_password(const char *password, Error **errp)
{ unavailable(errp); }
bool qmp_add_client_vnc(int fd, bool has_skipauth, bool skipauth,
                        bool has_tls, bool tls, Error **errp)
{ unavailable(errp); return false; }
#endif
#ifdef CONFIG_DBUS_DISPLAY
bool qmp_add_client_dbus_display(int fd, bool has_skipauth, bool skipauth,
                                 bool has_tls, bool tls, Error **errp)
{ unavailable(errp); return false; }
#endif
#ifdef CONFIG_PIXMAN
void coroutine_fn qmp_screendump(const char *filename, const char *device,
                                 bool has_head, int64_t head, bool has_format,
                                 ImageFormat format, Error **errp)
{ unavailable(errp); }
#endif
