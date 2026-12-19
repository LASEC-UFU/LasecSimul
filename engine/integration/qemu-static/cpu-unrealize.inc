/* Remove CPU registrations after owner/AS/TCG retirement, before the RCU join.
 * The ARMv7M parent and other devices still own the CPU object and its state.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "exec/gdbstub.h"
#include "qemu/main-loop.h"
#include "lqemu/stop-protocol.h"
typedef struct LqCpuUnrealized {
    CPUState *cpu;
    Object *parent;
} LqCpuUnrealized;
static GArray *lq_cpu_unrealized;
static unsigned lq_cpu_reset_removed, lq_cpu_vmstate_removed, lq_cpu_gdb_arrays;
#include "lqemu-cpu-mpu-exit.inc"

void lqemu_cpu_unrealize_prepare(void)
{
    const char *enabled = getenv("LASECSIMUL_LQEMU_CPU_UNREALIZE");
    if (!enabled || strcmp(enabled, "1") || lq_cpu_unrealized) return;
    assert(bql_locked());
    if (!lqemu_inproc_io_cleanup_synchronized()) {
        fprintf(stderr, "[LQEMU] CPU unrealize refused: coordinated owner/I/O completion required\n");
        return;
    }
    CPUState *cpu;
    unsigned count = 0;
    CPU_FOREACH(cpu) {
        if (cpu->running || !cpu->stopped || cpu->cpu_ases || cpu->as || cpu->cpu_ases_count ||
            cpu->tb_jmp_cache || !cpu_work_list_empty(cpu) || !qdev_is_realized(DEVICE(cpu)) ||
            !OBJECT(cpu)->parent || !lqemu_armv7m_cpu_reset_handlers(cpu, false)) {
            fprintf(stderr, "[LQEMU] CPU unrealize refused: AS/TCG/work/parent/reset prerequisites required\n");
            return;
        }
        ++count;
    }
    if (!count) return;
    lq_cpu_unrealized = g_array_new(false, false, sizeof(LqCpuUnrealized));
    CPU_FOREACH(cpu) {
        LqCpuUnrealized record = {cpu, OBJECT(cpu)->parent};
        object_ref(OBJECT(cpu));
        g_array_append_val(lq_cpu_unrealized, record);
    }
    for (unsigned i = 0; i < lq_cpu_unrealized->len; ++i) {
        cpu = g_array_index(lq_cpu_unrealized, LqCpuUnrealized, i).cpu;
        unsigned before = lqemu_vmstate_opaque_entries(cpu);
        lq_cpu_reset_removed += lqemu_armv7m_cpu_reset_handlers(cpu, true);
        qdev_unrealize(DEVICE(cpu));
        assert(!qdev_is_realized(DEVICE(cpu)) && cpu->cpu_index == UNASSIGNED_CPU_INDEX);
        assert(!lqemu_vmstate_opaque_entries(cpu) && !lqemu_armv7m_cpu_reset_handlers(cpu, false));
        lq_cpu_vmstate_removed += before;
        if (cpu->gdb_regs) {
            gdb_unregister_coprocessor_all(cpu);
            ++lq_cpu_gdb_arrays;
        }
        assert(!cpu->gdb_regs && !cpu->gdb_num_regs && !cpu->gdb_num_g_regs);
    }
    assert(!first_cpu);
    fprintf(stderr, "[LQEMU] CPU registrations retired cpus=%u reset=%u vmstate=%u gdbArrays=%u listed=0; RCU completion required\n",
            count, lq_cpu_reset_removed, lq_cpu_vmstate_removed, lq_cpu_gdb_arrays);
}

void lqemu_cpu_unrealize_report(bool rcu_joined)
{
    lqemu_cpu_mpu_report(rcu_joined);
    if (!lq_cpu_unrealized) {
        const char *trace = getenv("LASECSIMUL_LQEMU_CPU_UNREALIZE_TRACE");
        if (trace && !strcmp(trace, "1")) {
            CPUState *cpu;
            unsigned cpus = 0, realized = 0, reset = 0, vmstate = 0, gdb = 0;
            CPU_FOREACH(cpu) {
                ++cpus; realized += qdev_is_realized(DEVICE(cpu));
                reset += lqemu_armv7m_cpu_reset_handlers(cpu, false);
                vmstate += lqemu_vmstate_opaque_entries(cpu);
                gdb += cpu->gdb_regs != NULL;
            }
            fprintf(stderr, "[LQEMU] CPU registrations retained cpus=%u realized=%u reset=%u vmstate=%u gdbArrays=%u\n",
                    cpus, realized, reset, vmstate, gdb);
        }
        return;
    }
    assert(rcu_joined);
    assert(bql_locked() && !first_cpu);
    unsigned count = lq_cpu_unrealized->len;
    for (unsigned i = 0; i < count; ++i) {
        LqCpuUnrealized *record = &g_array_index(lq_cpu_unrealized, LqCpuUnrealized, i);
        CPUState *cpu = record->cpu;
        assert(!qdev_is_realized(DEVICE(cpu)) && OBJECT(cpu)->parent == record->parent);
        assert(!cpu->cpu_ases && !cpu->as && !cpu->cpu_ases_count && !cpu->tb_jmp_cache);
        assert(cpu_work_list_empty(cpu) && !cpu->gdb_regs);
        assert(!lqemu_vmstate_opaque_entries(cpu) && !lqemu_armv7m_cpu_reset_handlers(cpu, false));
        object_unref(OBJECT(cpu)); /* Only our temporary reference; parent remains. */
    }
    g_array_free(lq_cpu_unrealized, true);
    lq_cpu_unrealized = NULL;
    fprintf(stderr, "[LQEMU] CPU registrations quiescent cpus=%u listed=0 reset=0 vmstate=0 gdbArrays=0; parent objects retained\n", count);
}
