/* Only the test interposes SetEvent to hold a real admitted callback.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifdef _WIN32
#include <windows.h>
BOOL WINAPI LqInprocTestSetEvent(HANDLE event);
#define SetEvent LqInprocTestSetEvent
#endif
#ifndef LQEMU_PROCESS_MANAGER_SOURCE
#define LQEMU_PROCESS_MANAGER_SOURCE "../../../src/mcu/qemu/QemuProcessManager.cpp"
#endif
#include LQEMU_PROCESS_MANAGER_SOURCE
