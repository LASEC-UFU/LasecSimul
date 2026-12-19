/* Stop publishing CPU-AS work, service existing callbacks, then retire storage.
 * CPU objects, guest RAM and global address spaces remain alive.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "sysemu/cpus.h"
static bool lq_cpu_as_retirement_started;
static unsigned lq_cpu_as_spaces_retired, lq_cpu_as_arrays_retired;

static void lq_cpu_as_owner_barrier(CPUState *cpu, run_on_cpu_data data)
{
    unsigned *completed = data.host_ptr;
    assert(current_cpu == cpu && qemu_cpu_is_self(cpu) && bql_locked() && !cpu->running);
    /* Unregistration's queued commit must still see live CPUAddressSpace
     * storage. This barrier follows it in the same real CPU queue. */
    assert(cpu->cpu_ases && cpu->as && cpu->cpu_ases_count == cpu->num_ases);
    for (int i = 0; i < cpu->num_ases; ++i) {
        CPUAddressSpace *slot = &cpu->cpu_ases[i];
        assert(slot->as && !slot->tcg_as_listener.address_space);
        assert(slot->memory_dispatch == address_space_to_dispatch(slot->as));
    }
    ++*completed;
}

static bool lq_cpu_as_retire_all(void)
{
    assert(bql_locked() && tcg_enabled());
    if (lq_cpu_as_retirement_started) return true;
    CPUState *cpu;
    unsigned cpus = 0, spaces = 0, barriers = 0, pending = 0;
    /* Validate the whole set before unregistration. Partly destroyed arrays
     * have no slot-liveness contract in the retained backend. */
    CPU_FOREACH(cpu) {
        if (!cpu->cpu_ases) continue;
        if (cpu->running || !cpu->stopped || !cpu->halt_cond ||
            cpu->cpu_ases_count != cpu->num_ases || cpu->num_ases <= 0) return false;
        for (int i = 0; i < cpu->num_ases; ++i) {
            CPUAddressSpace *slot = &cpu->cpu_ases[i];
            if (!slot->as || slot->tcg_as_listener.address_space != slot->as) return false;
        }
        ++cpus; spaces += cpu->num_ases;
    }
    if (!cpus) return false;
    /* Remove every producer first, while all slots and their dispatches live.
     * Unregister itself queues one final commit; do not free its opaque yet. */
    CPU_FOREACH(cpu) {
        if (!cpu->cpu_ases) continue;
        for (int i = 0; i < cpu->num_ases; ++i) {
            memory_listener_unregister(&cpu->cpu_ases[i].tcg_as_listener);
        }
    }
    CPU_FOREACH(cpu) {
        if (!cpu->cpu_ases) continue;
        pending += !cpu_work_list_empty(cpu);
        run_on_cpu(cpu, lq_cpu_as_owner_barrier, RUN_ON_CPU_HOST_PTR(&barriers));
    }
    assert(barriers == cpus);
    lq_cpu_as_retirement_started = true;
    lq_cpu_as_count_retirement = true;
    CPU_FOREACH(cpu) {
        if (!cpu->cpu_ases) continue;
        unsigned count = cpu->num_ases;
        for (unsigned i = 0; i < count; ++i) cpu_address_space_destroy(cpu, i);
        assert(!cpu->cpu_ases && !cpu->as && !cpu->cpu_ases_count);
        ++lq_cpu_as_arrays_retired;
    }
    lq_cpu_as_count_retirement = false;
    lq_cpu_as_spaces_retired = spaces;
    fprintf(stderr, "[LQEMU] CPU address spaces retired cpus=%u spaces=%u ownerBarriers=%u pendingBeforeBarrier=%u; RCU completion required\n",
            cpus, spaces, barriers, pending);
    return true;
}

static void lq_cpu_as_report_release(void)
{
    if (!lq_cpu_as_retirement_started) {
        const char *trace = getenv("LASECSIMUL_LQEMU_CPU_AS_TRACE");
        if (trace && !strcmp(trace, "1")) {
            CPUState *cpu;
            unsigned cpus = 0, spaces = 0, arrays = 0, aliases = 0;
            CPU_FOREACH(cpu) {
                ++cpus;
                if (cpu->cpu_ases) { ++arrays; spaces += cpu->cpu_ases_count; }
                aliases += cpu->as != NULL;
            }
            fprintf(stderr, "[LQEMU] CPU address spaces retained cpus=%u spaces=%u arrays=%u aliases=%u\n",
                    cpus, spaces, arrays, aliases);
        }
        return;
    }
    unsigned freed = qatomic_read(&lq_cpu_as_storage_freed);
    assert(freed == lq_cpu_as_spaces_retired);
    CPUState *cpu;
    CPU_FOREACH(cpu) assert(!cpu->cpu_ases && !cpu->as && !cpu->cpu_ases_count);
    fprintf(stderr, "[LQEMU] CPU address spaces released callbacks=%u spaces=%u arrays=%u aliases=0\n",
            freed, lq_cpu_as_spaces_retired, lq_cpu_as_arrays_retired);
}
