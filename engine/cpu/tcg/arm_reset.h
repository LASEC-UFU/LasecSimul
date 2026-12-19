/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_ARM_RESET_H
#define LQEMU_TCG_ARM_RESET_H
#include "arm_run.h"

/* Owner under BQL, live non-v8 ARMv7-M Main CPU in its realized ARMv7M
 * container, between slices with balanced precise-icount counters.
 * Resets CPU/NVIC/SysTick/DWT through native reset interfaces. External
 * devices and all RAM/ROM/mappings are retained; externally asserted IRQ
 * levels are resampled. GDB points and step configuration are retained,
 * but transient hit state and pre-reset client exit requests are cleared.
 * POWER zeros the API-local cycle count; SYSTEM preserves it. Neither
 * rewinds the shared native timeline. A prepared allowance is cancelled,
 * so normal icount processing/preparation must precede execution again.
 * Caller coordinates foreign request producers and other lifecycle users.
 */
int lq_tcg_arm_reset(LqTcgArmRunner *runner, LqReset kind);
#endif
