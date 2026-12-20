/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_SYSTICK_H
#define LQEMU_TCG_ARM_SYSTICK_H
#include "ptimer_core.h"
#include "qemu/typedefs.h"

typedef struct LqTcgArmSystick {
    LqTcgPtimerCore route;
    CPUState *cpu;
} LqTcgArmSystick;

void lq_tcg_arm_systick_init(LqTcgArmSystick *);
/* Realized non-v8 ARMv7-M Main CPU, on its owner under BQL between slices,
 * precise icount, no replay. Transfers the actual non-secure SysTick ptimer
 * to the supplied Core queue, including when currently disabled.
 * Caller owns lifetimes and consistent logical clock/deadline mapping.
 * Explicitly unbind before destroying the CPU, queue or caller storage.
 * This does not drive CPU time or install a complete scheduler/backend.
 */
int lq_tcg_arm_systick_bind(LqTcgArmSystick *, CPUState *, const LqTcgPtimerHost *);
/* Owner between slices. Stops the timer and releases its queue reservation;
 * transparent system pause keeps the binding and suspends queue advancement. */
int lq_tcg_arm_systick_unbind(LqTcgArmSystick *);
#endif
