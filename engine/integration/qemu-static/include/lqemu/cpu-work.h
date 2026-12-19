/* Owner-thread CPU queue drain at cooperative fiber exit.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_CPU_WORK_H
#define LQEMU_CPU_WORK_H
#include "qemu/typedefs.h"
void lqemu_cpu_drain_work(CPUState *cpu);
void lqemu_cpu_io_cleanup_probe(CPUState *cpu, unsigned phase);
#endif
