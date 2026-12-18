/* Contract fixture linked to either action implementation with a watchdog
 * observer that sees ordering/error forwarding. No VM required.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "sysemu/runstate-action.h"
#include <stdio.h>
static unsigned calls, failures;
static RebootAction expected_reboot;
static ShutdownAction expected_shutdown;
static PanicAction expected_panic;
static WatchdogAction expected_watchdog;
static Error **expected_error;
#define CHECK(x) do { if (!(x)) { if (failures++ < 8) fprintf(stderr, "%d: %s\n", __LINE__, #x); } } while (0)
void qmp_watchdog_set_action(WatchdogAction action, Error **errp) {
    ++calls;
    CHECK(action == expected_watchdog && errp == expected_error);
    CHECK(reboot_action == expected_reboot && panic_action == expected_panic && shutdown_action == expected_shutdown);
    /* Callback side effects must survive the remaining update. */
    panic_action = PANIC_ACTION_PAUSE;
}
int main(void) {
    CHECK(reboot_action == REBOOT_ACTION_RESET && shutdown_action == SHUTDOWN_ACTION_POWEROFF && panic_action == PANIC_ACTION_SHUTDOWN);
    unsigned cases = 0;
    for (unsigned mask = 0; mask < 16; ++mask)
        for (int r = 0; r < REBOOT_ACTION__MAX; ++r)
            for (int s = 0; s < SHUTDOWN_ACTION__MAX; ++s)
                for (int p = 0; p < PANIC_ACTION__MAX; ++p)
                    for (int w = 0; w < WATCHDOG_ACTION__MAX; ++w) {
                        reboot_action = REBOOT_ACTION_RESET;
                        shutdown_action = SHUTDOWN_ACTION_POWEROFF;
                        panic_action = PANIC_ACTION_SHUTDOWN;
                        expected_reboot = mask & 1 ? (RebootAction)r : REBOOT_ACTION_RESET;
                        expected_shutdown = SHUTDOWN_ACTION_POWEROFF;
                        expected_panic = mask & 4 ? (PanicAction)p : PANIC_ACTION_SHUTDOWN;
                        expected_watchdog = (WatchdogAction)w;
                        Error *error = NULL; expected_error = cases & 1 ? &error : NULL;
                        unsigned before = calls;
                        qmp_set_action(mask & 1, (RebootAction)r, mask & 2, (ShutdownAction)s, mask & 4, (PanicAction)p, mask & 8, (WatchdogAction)w, expected_error);
                        CHECK(calls == before + ((mask & 8) != 0));
                        CHECK(reboot_action == expected_reboot);
                        CHECK(shutdown_action == (mask & 2 ? (ShutdownAction)s : SHUTDOWN_ACTION_POWEROFF));
                        CHECK(panic_action == (mask & 8 ? PANIC_ACTION_PAUSE : expected_panic));
                        ++cases;
                    }
    printf("lifecycle actions: %u cases, %u failures\n", cases, failures);
    return failures != 0;
}
