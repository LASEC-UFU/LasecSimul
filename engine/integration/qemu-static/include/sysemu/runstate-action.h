/* MCU lifecycle action interface. Independently implemented declarations.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_RUNSTATE_ACTION_H
#define LQEMU_RUNSTATE_ACTION_H
#include "qapi/qapi-commands-run-state.h"
extern RebootAction reboot_action;
extern ShutdownAction shutdown_action;
extern PanicAction panic_action;
#endif
