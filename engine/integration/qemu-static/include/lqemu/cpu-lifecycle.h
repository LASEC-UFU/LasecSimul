/* CPU registration retirement, retaining the object owned by its device tree.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_CPU_LIFECYCLE_H
#define LQEMU_CPU_LIFECYCLE_H
#include "qemu/typedefs.h"
bool lqemu_reset_handler_present(void (*handler)(void *), void *opaque);
unsigned lqemu_armv7m_cpu_reset_handlers(CPUState *cpu, bool remove);
unsigned lqemu_vmstate_opaque_entries(const void *opaque);
void lqemu_cpu_unrealize_prepare(void);
void lqemu_cpu_unrealize_report(bool rcu_joined);
size_t lqemu_arm_mpu_storage(CPUState *cpu, bool release);
#endif
