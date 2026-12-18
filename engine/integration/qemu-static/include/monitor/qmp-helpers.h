/* Internal command dispatch boundaries; no display or transport state.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_QMP_HELPERS_H
#define LQEMU_QMP_HELPERS_H
#include "qapi/error.h"
bool qmp_add_client_spice(int fd, bool has_skipauth, bool skipauth,
                          bool has_tls, bool tls, Error **errp);
#ifdef CONFIG_VNC
bool qmp_add_client_vnc(int fd, bool has_skipauth, bool skipauth,
                        bool has_tls, bool tls, Error **errp);
#endif
#ifdef CONFIG_DBUS_DISPLAY
bool qmp_add_client_dbus_display(int fd, bool has_skipauth, bool skipauth,
                                 bool has_tls, bool tls, Error **errp);
#endif
bool qmp_add_client_char(int fd, bool has_skipauth, bool skipauth,
                         bool has_tls, bool tls, const char *protocol, Error **errp);
#endif
