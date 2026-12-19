/* Close I/O services while shared transport is still mapped, after owner exit.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static void lq_simul_cleanup(int status)
{
    const char *enabled = getenv("LASECSIMUL_LQEMU_IO_CLEANUP");
    if (!enabled || strcmp(enabled, "1") || !lqemu_inproc_vcpu_quiescent()) return;
    assert(bql_locked());
    CPUState *cpu;
    CPU_FOREACH(cpu) {
        assert(!cpu->running);
        /* The exit predicate also covers a fiber never entered by the host. */
        cpu->stop = false;
        cpu->stopped = true;
    }
    /* Cleanup may poll timers while draining I/O. Prevent this producer from
     * publishing to the transport again, before any service is destroyed. */
    if (qtimer) {
        timer_del(qtimer);
        assert(!timer_pending(qtimer));
        timer_deinit(qtimer);
        free(qtimer);
        qtimer = NULL;
    }
    if (main_loop_idle_wake_hook == simuMainLoopWakeRequested) {
        main_loop_idle_wake_hook = NULL;
    }
    lqemu_inproc_io_cleanup_begin();
    qemu_cleanup(status);
    fprintf(stderr, "[LQEMU] I/O services cleaned before transport unmap; heartbeat=0 wakeHook=0\n");
    lqemu_inproc_io_cleanup_done();
}
