/* Service existing work before the owner fiber detaches. This does not close
 * producers or authorize freeing the CPU, and cannot service a never-run fiber.
 * SPDX-License-Identifier: GPL-3.0-or-later */
typedef struct LqCpuWorkProbe {
    CPUState *cpu;
    QemuEvent ready;
    unsigned order;
    bool returned;
} LqCpuWorkProbe;

static void lq_cpu_work_nested(CPUState *cpu, run_on_cpu_data data)
{
    LqCpuWorkProbe *probe = data.host_ptr;
    assert(current_cpu == cpu && qemu_cpu_is_self(cpu) && bql_locked());
    assert(probe->order == 3); probe->order = 4;
}

static void lq_cpu_work_async(CPUState *cpu, run_on_cpu_data data)
{
    LqCpuWorkProbe *probe = data.host_ptr;
    assert(current_cpu == cpu && qemu_cpu_is_self(cpu) && bql_locked());
    assert(probe->order == 0); probe->order = 1;
    async_run_on_cpu(cpu, lq_cpu_work_nested, data);
}

static void lq_cpu_work_exclusive(CPUState *cpu, run_on_cpu_data data)
{
    LqCpuWorkProbe *probe = data.host_ptr;
    assert(current_cpu == cpu && qemu_cpu_is_self(cpu) && !bql_locked());
    assert(cpu->exclusive_context_count && probe->order == 1); probe->order = 2;
}

static void lq_cpu_work_sync(CPUState *cpu, run_on_cpu_data data)
{
    LqCpuWorkProbe *probe = data.host_ptr;
    assert(current_cpu == cpu && qemu_cpu_is_self(cpu) && bql_locked());
    assert(probe->order == 2); probe->order = 3;
}

static void *lq_cpu_work_caller(void *opaque)
{
    LqCpuWorkProbe *probe = opaque;
    bql_lock();
    assert(!qemu_cpu_is_self(probe->cpu));
    /* The owner waits for this event and then reacquires BQL. It can only
     * acquire it after run_on_cpu has queued its stack item and waited. */
    qemu_event_set(&probe->ready);
    run_on_cpu(probe->cpu, lq_cpu_work_sync, RUN_ON_CPU_HOST_PTR(probe));
    probe->returned = true;
    bql_unlock();
    return NULL;
}

static unsigned lq_cpu_work_snapshot(CPUState *cpu, unsigned *sync, unsigned *exclusive)
{
    struct qemu_work_item *item;
    unsigned count = 0;
    *sync = *exclusive = 0;
    qemu_mutex_lock(&cpu->work_mutex);
    QSIMPLEQ_FOREACH(item, &cpu->work_list, node) {
        ++count; *sync += !item->free; *exclusive += item->exclusive;
    }
    qemu_mutex_unlock(&cpu->work_mutex);
    return count;
}

void lqemu_cpu_drain_work(CPUState *cpu)
{
    assert(current_cpu == cpu && qemu_cpu_is_self(cpu) && bql_locked() && !cpu->running);
    const char *enabled = getenv("LASECSIMUL_LQEMU_CPU_WORK_SELFTEST");
    bool test = enabled && !strcmp(enabled, "1");
    LqCpuWorkProbe probe = { .cpu = cpu };
    QemuThread caller;
    if (test) {
        qemu_event_init(&probe.ready, false);
        async_run_on_cpu(cpu, lq_cpu_work_async, RUN_ON_CPU_HOST_PTR(&probe));
        async_safe_run_on_cpu(cpu, lq_cpu_work_exclusive, RUN_ON_CPU_HOST_PTR(&probe));
        qemu_thread_create(&caller, "lq-cpu-work", lq_cpu_work_caller, &probe, QEMU_THREAD_JOINABLE);
        bql_unlock();
        qemu_event_wait(&probe.ready);
        bql_lock();
    }
    unsigned sync, exclusive;
    unsigned initial = lq_cpu_work_snapshot(cpu, &sync, &exclusive);
    if (test) assert(initial >= 3 && sync >= 1 && exclusive >= 1);
    process_queued_cpu_work(cpu);
    if (test) {
        bql_unlock();
        qemu_thread_join(&caller);
        bql_lock();
        assert(probe.returned && probe.order == 4);
        qemu_event_destroy(&probe.ready);
    }
    unsigned remaining_sync, remaining_exclusive;
    unsigned pending = lq_cpu_work_snapshot(cpu, &remaining_sync, &remaining_exclusive);
    fprintf(stderr, "[LQEMU] CPU work drained initial=%u synchronous=%u exclusive=%u observedPending=%u\n",
            initial, sync, exclusive, pending);
    if (test) {
        assert(!pending);
        fprintf(stderr, "[LQEMU] CPU work drain selftest async=2 exclusive=1 synchronous=1 returned=1 pending=0\n");
    }
}
