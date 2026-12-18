/* Independently implemented lifecycle action selection for the MCU profile.
 * Optional updates are independent; watchdog sees reboot/panic changes before
 * the shutdown policy is committed. No QEMU option parser is required here.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "sysemu/runstate-action.h"

RebootAction reboot_action = REBOOT_ACTION_RESET;
PanicAction panic_action = PANIC_ACTION_SHUTDOWN;
ShutdownAction shutdown_action = SHUTDOWN_ACTION_POWEROFF;

void qmp_set_action(bool has_reboot, RebootAction reboot,
                    bool has_shutdown, ShutdownAction shutdown,
                    bool has_panic, PanicAction panic,
                    bool has_watchdog, WatchdogAction watchdog, Error **errp)
{
    reboot_action = has_reboot ? reboot : reboot_action;
    panic_action = has_panic ? panic : panic_action;
    if (has_watchdog) qmp_watchdog_set_action(watchdog, errp);
    shutdown_action = has_shutdown ? shutdown : shutdown_action;
}
