/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_IRQ_H
#define LQEMU_TCG_ARM_IRQ_H
#include "qemu/typedefs.h"
#include <stdbool.h>

/* External NVIC input index, not an exception number. The CPU owner calls
 * this under BQL between slices. NVIC retains its architectural edge/pending
 * semantics; lowering a line does not clear an already pending interrupt.
 * CPUState and its NVIC must remain alive throughout the call.
 */
bool lq_tcg_arm_set_irq(CPUState *cpu, unsigned line, bool level);
#endif
