/* The owner runs queued CPU callbacks while I/O services are being retired.
 * No guest instruction executes in this phase. No module-unload approval.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static bool lq_stop_negotiated, lq_stop_parked, lq_stop_io_done, lq_stop_detached;
static QemuCond lq_stop_cond;
bool (*lqemu_cpu_as_retire_hook)(void);
void (*lqemu_cpu_as_report_hook)(void);

static void lq_stop_retire_cpu_address_spaces(void)
{
    const char *enabled = getenv("LASECSIMUL_LQEMU_CPU_AS_RELEASE");
    if (!enabled || strcmp(enabled, "1")) return;
    const char *flags[] = { "LASECSIMUL_LQEMU_RCU_STOP", "LASECSIMUL_LQEMU_TCG_RELEASE", "LASECSIMUL_LQEMU_CPU_TCG_RELEASE" };
    for (unsigned i = 0; i < G_N_ELEMENTS(flags); ++i) {
        const char *value = getenv(flags[i]);
        if (!value || strcmp(value, "1")) {
            fprintf(stderr, "[LQEMU] CPU address-space retirement refused: RCU/TCG/CPU prerequisites required\n");
            return;
        }
    }
    if (!lqemu_cpu_as_retire_hook || !lqemu_cpu_as_retire_hook()) {
        fprintf(stderr, "[LQEMU] CPU address-space retirement refused: physical backend or complete live slots required\n");
    }
}

unsigned lqemu_inproc_negotiate_stop_protocol(void)
{
#if defined(_WIN32) && defined(LQEMU_LIBRARY)
    const char *enabled = getenv("LASECSIMUL_LQEMU_DRAIN_THROUGH_IO");
    const char *cleanup = getenv("LASECSIMUL_LQEMU_IO_CLEANUP");
    if (lqemu_inproc_fiber_mode() && enabled && !strcmp(enabled, "1") &&
        cleanup && !strcmp(cleanup, "1")) {
        if (!lq_stop_negotiated) {
            qemu_cond_init(&lq_stop_cond);
            lq_stop_negotiated = true;
        }
        return 2;
    }
#endif
    return 0;
}

bool lqemu_inproc_vcpu_quiescent(void)
{
    return lqemu_inproc_vcpu_exited() ||
        (lq_stop_negotiated && qatomic_read(&lq_stop_parked));
}

void lqemu_inproc_service_io_cleanup(void)
{
    if (!lq_stop_negotiated) return;
    assert(bql_locked());
    CPUState *cpu;
    CPU_FOREACH(cpu) {
        assert(!cpu->running);
        cpu->stop = false;
        cpu->stopped = true;
    }
    qatomic_set(&lq_stop_parked, true);
    fprintf(stderr, "[LQEMU] CPU owner parked for I/O cleanup; guest execution stopped\n");
    while (!qatomic_read(&lq_stop_io_done)) {
        CPU_FOREACH(cpu) {
            current_cpu = cpu;
            process_queued_cpu_work(cpu);
        }
        rr_fiber_yield();
    }
}

void lqemu_inproc_io_cleanup_begin(void)
{
    if (!lq_stop_negotiated) return;
    assert(bql_locked() && qatomic_read(&lq_stop_parked));
    CPUState *cpu;
    CPU_FOREACH(cpu) lqemu_cpu_io_cleanup_probe(cpu, 1);
}

void lqemu_inproc_io_cleanup_done(void)
{
    if (!lq_stop_negotiated || qatomic_read(&lq_stop_io_done)) return;
    assert(bql_locked() && qatomic_read(&lq_stop_parked));
    CPUState *cpu;
    CPU_FOREACH(cpu) lqemu_cpu_io_cleanup_probe(cpu, 2);
    lq_stop_retire_cpu_address_spaces();
    qatomic_set(&lq_stop_io_done, true);
    while (!qatomic_read(&lq_stop_detached)) qemu_cond_wait_bql(&lq_stop_cond);
    /* The owner broadcast while holding BQL, then released it without any
     * further condition access. This waiter has now reacquired BQL. */
    qemu_cond_destroy(&lq_stop_cond);
    fprintf(stderr, "[LQEMU] I/O cleanup and CPU owner detach synchronized\n");
}

void lqemu_inproc_owner_detached(void)
{
    if (!lq_stop_negotiated) return;
    assert(bql_locked() && qatomic_read(&lq_stop_io_done));
    qatomic_set(&lq_stop_detached, true);
    qemu_cond_broadcast(&lq_stop_cond);
}

bool lqemu_inproc_io_cleanup_synchronized(void)
{
    return lq_stop_negotiated && qatomic_read(&lq_stop_io_done) && qatomic_read(&lq_stop_detached);
}
