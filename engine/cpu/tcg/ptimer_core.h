/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_PTIMER_CORE_H
#define LQEMU_TCG_PTIMER_CORE_H
#include "hw/ptimer.h"
#include "qemu/thread.h"
#include "lqemu/events.h"

typedef struct LqTcgPtimerHost {
    LqEvents *events;
    void *opaque;
    int64_t (*now_ns)(void *opaque);
    int (*deadline_ps)(void *opaque, int64_t native_ns, LqTime *edge);
    void (*failed)(void *opaque, int status);
    uint32_t priority;
    /* Optional notification after scheduling/canceling. May request a CPU
     * slice exit so a guest-programmed earlier deadline bounds the next slice.
     * Must not destroy/rebind the timer, dispatch the queue or change its time. */
    void (*changed)(void *opaque);
} LqTcgPtimerHost;

typedef struct LqTcgPtimerCore {
    ptimer_state *timer;
    LqTcgPtimerHost host;
    LqEvent event;
    QemuThread owner;
    struct LqTcgPtimerCore *next;
    int64_t last_now_ns;
    int status;
    bool executing;
} LqTcgPtimerCore;

/* Initialize fresh caller-owned storage. Binding requires BQL and one owner;
 * host clock/mapping callbacks are pure, monotonic and use the same logical
 * timer domain. Timer, queue, host and this storage outlive the binding.
 * Bind reserves a queue slot and atomically transfers an existing expiration
 * from the native queue; refusal leaves the native timer and queue unchanged.
 * Native ptimer operations on a binding require that owner under BQL.
 * A mapping/order failure stops the timer and current queue run, then reports
 * once through failed(); that callback must not destroy objects inline.
 * VMState save/load is refused while bound: its old wire format cannot encode
 * this ownership or clock mapping. This is not full CPU snapshot application.
 */
void lq_tcg_ptimer_core_init(LqTcgPtimerCore *);
int lq_tcg_ptimer_core_bind(LqTcgPtimerCore *, ptimer_state *, const LqTcgPtimerHost *);
/* Explicitly pause via native ptimer_stop, cancel the Core event and release
 * ownership. Does not rearm a native timer. Transparent simulation pause keeps
 * the binding and stops advancing the queue instead. */
int lq_tcg_ptimer_core_unbind(LqTcgPtimerCore *);
/* Diagnostic only: opt-in, bounded trace of the 168 MHz/1 ms SysTick.
 * Called under BQL by the device tick before IRQ publication. */
bool lq_tcg_ptimer_core_trace(ptimer_state *);
#endif
