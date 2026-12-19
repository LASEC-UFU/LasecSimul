/* Physical backend lifecycle hooks; called under BQL during coordinated stop.
 * A backend without these hooks cannot retire its CPU address spaces here.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_CPU_ADDRESS_SPACE_EXIT_H
#define LQEMU_CPU_ADDRESS_SPACE_EXIT_H
extern bool (*lqemu_cpu_as_retire_hook)(void);
extern void (*lqemu_cpu_as_report_hook)(void);
#endif
