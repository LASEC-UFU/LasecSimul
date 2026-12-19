/* Retire transport-owned producers before normal QEMU I/O cleanup.
 * Shared mappings and borrowed peripheral timers remain owned elsewhere.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static VMChangeStateEntry *lq_vnext_vm_handler;
static void lq_vnext_cleanup(int status)
{
    const char *enabled = getenv("LASECSIMUL_LQEMU_IO_CLEANUP");
    if (!enabled || strcmp(enabled, "1") || !lqemu_inproc_vcpu_quiescent()) return;
    assert(bql_locked());
    CPUState *cpu;
    CPU_FOREACH(cpu) {
        assert(!cpu->running);
        /* vCPU exit above proves no owner can execute again. I/O may have
         * resumed runstate without ever creating a fiber. created is already
         * true in rr_start_vcpu_thread and cannot distinguish that case. */
        cpu->stop = false;
        cpu->stopped = true;
    }
    if (lq_vnext_vm_handler) {
        qemu_del_vm_change_state_handler(lq_vnext_vm_handler);
        lq_vnext_vm_handler = NULL;
    }
#ifdef _WIN32
    qemu_del_wait_object(vnext_core_event, vnext_resume, NULL);
#else
    qemu_set_fd_handler(vnext_core_event, NULL, NULL, NULL);
#endif
    if (vnext_heartbeat_timer) {
        timer_del(vnext_heartbeat_timer);
        timer_free(vnext_heartbeat_timer);
        vnext_heartbeat_timer = NULL;
    }
    if (vnext_lockstep_timer) {
        timer_del(vnext_lockstep_timer);
        timer_free(vnext_lockstep_timer);
        vnext_lockstep_timer = NULL;
    }
    vnext_transport_ready = false;
    vnext_vm_started = false;
    lqemu_inproc_io_cleanup_begin();
    qemu_cleanup(status);
    fprintf(stderr, "[LQEMU] I/O services cleaned transport=vnext timers=0 doorbellWatch=0 vmHandler=0\n");
    lqemu_inproc_io_cleanup_done();
}
