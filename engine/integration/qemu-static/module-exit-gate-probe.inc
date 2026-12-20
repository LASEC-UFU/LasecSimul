/* Test-only composition after the full module runner. Never in the normal DLL.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static struct {
    QemuThread worker;
    QemuSemaphore admitted, release;
    unsigned phase;
    int owner;
    bool accepted;
} gate_probe;
static __thread bool gate_probe_producer;
bool __real_lq_tcg_request_exit(CPUState *);
bool __wrap_lq_tcg_request_exit(CPUState *);
bool lq_tcg_module_stop(void);

bool __wrap_lq_tcg_request_exit(CPUState *cpu)
{
    if (gate_probe_producer) {
        qemu_sem_post(&gate_probe.admitted);
        g_assert(qemu_sem_timedwait(&gate_probe.release, 5000) == 0);
    }
    return __real_lq_tcg_request_exit(cpu);
}
static void *gate_probe_request(void *opaque)
{
    gate_probe_producer = true;
    gate_probe.accepted = lq_tcg_arm_runner_request_exit(&module.runner);
    return NULL;
}
bool lq_tcg_module_stop(void)
{
    if (!qatomic_read(&module.ready)) return lq_actual_module_stop();
    g_assert(bql_locked());
    if (gate_probe.phase == 0) {
        gate_probe.owner = qemu_get_thread_id();
        qemu_sem_init(&gate_probe.admitted, 0);qemu_sem_init(&gate_probe.release, 0);
        qemu_thread_create(&gate_probe.worker, "held-exit-request", gate_probe_request, NULL, QEMU_THREAD_JOINABLE);
        g_assert(qemu_sem_timedwait(&gate_probe.admitted, 5000) == 0);
        g_assert(!lq_actual_module_stop());
        g_assert(module.runner.exit_gate.cpu == module.cpu && module.systick.route.timer);
        g_assert(!lq_tcg_arm_runner_request_exit(&module.runner));
        module_log("[LQEMU_EXIT_GATE_TEST] pending owner=%d\n", gate_probe.owner);
        gate_probe.phase = 1;
        return false;
    }
    g_assert(gate_probe.phase == 1 && gate_probe.owner == qemu_get_thread_id());
    module_log("[LQEMU_EXIT_GATE_TEST] resumed owner=%d\n", gate_probe.owner);
    qemu_sem_post(&gate_probe.release);
    bql_unlock();qemu_thread_join(&gate_probe.worker);bql_lock();
    g_assert(gate_probe.accepted && lq_actual_module_stop());
    g_assert(!module.runner.exit_gate.cpu && !module.runner.exit_gate.requested);
    g_assert(!lq_tcg_arm_runner_request_exit(&module.runner));
    qemu_sem_destroy(&gate_probe.admitted);qemu_sem_destroy(&gate_probe.release);
    gate_probe.phase = 2;
    module_log("[LQEMU_EXIT_GATE_TEST] drained owner=%d\n", gate_probe.owner);
    return true;
}
