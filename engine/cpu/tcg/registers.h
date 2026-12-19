/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_REGISTERS_H
#define LQEMU_TCG_REGISTERS_H
#include "qemu/typedefs.h"
#include <stdint.h>

/* Checked access to little-endian GDB wire registers of 32 or 64 bits.
 * The CPU owner calls under BQL between slices, keeping CPU/registry alive.
 * Numbers and architecture-specific write semantics come from the registered
 * GDB callbacks, not a copied private table. Unsupported callback writes
 * return -ENOTSUP. Validation failures do not invoke a setter; failed reads
 * leave value/bits untouched. This is not the complete public CPU backend.
 */
int lq_tcg_gdb_get_le(CPUState *cpu, unsigned reg, uint64_t *value, unsigned *bits);
int lq_tcg_gdb_set_le(CPUState *cpu, unsigned reg, uint64_t value);
#endif
