/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_DWT_CLOCK_H
#define LQEMU_TCG_ARM_DWT_CLOCK_H
#include "hw/misc/armv7m_dwt.h"
#include "qemu/timer.h"
/* Composed native DWT uses the bound SysTick logical clock on its owner/BQL.
 * Without binding (or for other clocks), the original native clock is used.
 * Caller must preserve a common logical epoch when binding/unbinding; changing
 * only the timer origin while retaining a native DWT origin is unsupported. */
int64_t lq_tcg_arm_dwt_clock(const ARMv7MDwtState *, QEMUClockType);
#endif
