/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "hw/arm/armv7m.h"
#include "arm_dwt_clock.h"
#include "ptimer_snapshot.h"
int64_t lq_tcg_arm_dwt_clock(const ARMv7MDwtState *dwt, QEMUClockType clock)
{
    Object *parent = OBJECT(dwt)->parent;
    if (clock == QEMU_CLOCK_VIRTUAL && parent && object_dynamic_cast(parent, TYPE_ARMV7M)) {
        ARMv7MState *system = ARMV7M(parent);
        ptimer_state *timer = system->systick[M_REG_NS].ptimer;
        if (timer && lq_tcg_ptimer_core_find(timer)) return lq_tcg_ptimer_core_now(timer);
    }
    return qemu_clock_get_ns(clock);
}
