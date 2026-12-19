/* A real I/O-thread stack request, serviced by the parked CPU owner.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static void lq_cpu_cleanup_probe_callback(CPUState *cpu, run_on_cpu_data data)
{
    bool *completed = data.host_ptr;
    assert(current_cpu == cpu && qemu_cpu_is_self(cpu) && bql_locked() && !cpu->running);
    *completed = true;
}

void lqemu_cpu_io_cleanup_probe(CPUState *cpu, unsigned phase)
{
    const char *enabled = getenv("LASECSIMUL_LQEMU_DRAIN_THROUGH_IO_SELFTEST");
    if (!enabled || strcmp(enabled, "1")) return;
    assert(bql_locked() && !qemu_cpu_is_self(cpu));
    bool completed = false;
    run_on_cpu(cpu, lq_cpu_cleanup_probe_callback, RUN_ON_CPU_HOST_PTR(&completed));
    assert(completed);
    fprintf(stderr, "[LQEMU] I/O cleanup CPU request phase=%u returned=1\n", phase);
}
