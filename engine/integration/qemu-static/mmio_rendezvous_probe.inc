/* Private single-owner probe, not a public CPU capability.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "exec/cpu-common.h"
static __thread struct {
    uint64_t allowed, denied, cycle;
    uint32_t address;
    unsigned size, write, enabled;
} lq_probe_gate;

__declspec(dllexport) int lq_test_io_gate(uint64_t allowed, unsigned enabled, uint64_t *stats)
{
    if (!stats || enabled > 2) return -EINVAL;
    if (bql_locked() || (current_cpu && (!qemu_cpu_is_self(current_cpu) || current_cpu->running))) return -EBUSY;
    stats[0]=lq_probe_gate.denied; stats[1]=lq_probe_gate.cycle;
    stats[2]=lq_probe_gate.address; stats[3]=lq_probe_gate.size; stats[4]=lq_probe_gate.write;
    lq_probe_gate.allowed=allowed; lq_probe_gate.enabled=enabled;
    return 0;
}

static void lq_probe_defer_io(LqTcgHostRegion *region, hwaddr offset, unsigned size, unsigned access)
{
    if (!lq_probe_gate.enabled) return;
    LqTcgHostIo *io=region->io; CPUState *cpu=io->cpu;
    uint64_t remaining=cpu->neg.icount_decr.u16.low+(uint64_t)cpu->icount_extra;
    g_assert(io->retracted<=io->granted && remaining<io->granted-io->retracted);
    uint64_t cycle=io->cycles+io->granted-io->retracted-remaining-1;
    if (cycle<=lq_probe_gate.allowed) return;
    ++lq_probe_gate.denied; lq_probe_gate.cycle=cycle;
    lq_probe_gate.address=region->base+offset; lq_probe_gate.size=size;
    lq_probe_gate.write=access==LQ_ACCESS_WRITE;
    g_assert(cpu->mem_io_pc);
    cpu->exception_index=EXCP_INTERRUPT;
    if (lq_probe_gate.enabled==2) cpu_loop_exit(cpu); /* Deliberately broken negative control. */
    cpu_loop_exit_restore(cpu,cpu->mem_io_pc);
}
