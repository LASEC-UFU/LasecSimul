/* Explicit rejection of an excluded interactive interface.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qapi/qapi-commands-misc.h"
#include "qemu/error-report.h"
#include "monitor/monitor.h"
#include "monitor/hmp.h"
void monitor_init_hmp(Chardev *chr, bool use_readline, Error **errp)
{
    error_setg(errp, "HMP is unavailable in the LQEMU MCU library profile");
}
char *qmp_human_monitor_command(const char *command, bool has_cpu, int64_t cpu, Error **errp)
{
    error_setg(errp, "HMP is unavailable in the LQEMU MCU library profile");
    return NULL;
}
bool hmp_handle_error(Monitor *mon, Error *error)
{
    if (!error) return false;
    error_report_err(error);
    return true;
}
