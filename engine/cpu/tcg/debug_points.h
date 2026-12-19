/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_DEBUG_POINTS_H
#define LQEMU_TCG_DEBUG_POINTS_H
#include "qemu/typedefs.h"
#include <stdbool.h>
#include <stdint.h>

/* Live CPU, owner thread under BQL, between slices. These use the native
 * debugger point lists. Insertion is idempotent for the same tuple;
 * removing a missing tuple returns -ENOENT. Watch access uses LqAccess
 * READ/WRITE bits; EXEC and unknown bits are rejected. Stops precede access.
 */
int lq_tcg_breakpoint(CPUState *cpu, uint32_t address, bool on);
int lq_tcg_watchpoint(CPUState *cpu, uint32_t address, uint32_t size,
                     unsigned access, bool on);
#endif
