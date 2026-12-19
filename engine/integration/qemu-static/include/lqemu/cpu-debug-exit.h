/* Debug storage retirement on the permanently stopped CPU owner.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_CPU_DEBUG_EXIT_H
#define LQEMU_CPU_DEBUG_EXIT_H
#include "qemu/typedefs.h"
struct CPUBreakpoint;
struct CPUWatchpoint;
int lqemu_cpu_debug_target_aliases(CPUState *cpu, bool clear);
void lqemu_cpu_debug_seed_target_aliases(CPUState *cpu, struct CPUBreakpoint *bp, struct CPUWatchpoint *wp);
bool lqemu_cpu_debug_cleanup_ready(void);
void lqemu_cpu_debug_cleanup(CPUState *cpu);
void lqemu_cpu_debug_report(void);
#endif
