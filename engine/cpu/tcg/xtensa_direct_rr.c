/* Explicit replacement for RR startup, not a new native CPU execution loop.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "accel/tcg/tcg-accel-ops-rr.h"
#include "xtensa_direct.h"
void rr_start_vcpu_thread(CPUState *cpu)
{
    int status=lq_tcg_xtensa_direct_create_cpu(cpu);
    if(status)g_error("direct Xtensa CPU startup refused (%d)",status);
}
void rr_kick_vcpu_thread(CPUState *unused)
{
    CPUState *cpu;CPU_FOREACH(cpu)cpu_exit(cpu);
}
