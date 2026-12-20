/* Included after retained SysTick headers, before its unmodified algorithms.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "hw/core/cpu.h"
#include "ptimer_core.h"
enum { LQ_SYS_READ, LQ_SYS_WRITE, LQ_SYS_RESET, LQ_SYS_CPU_CLOCK, LQ_SYS_REF_CLOCK };
typedef struct LqSystickWork {
    SysTickState *timer;
    unsigned operation;
    hwaddr address;
    uint64_t value, data;
    unsigned size;
    MemTxAttrs attrs;
    ClockEvent clock_event;
    MemTxResult result;
} LqSystickWork;
static bool lq_systick_forward(SysTickState *, unsigned operation, LqSystickWork *);
