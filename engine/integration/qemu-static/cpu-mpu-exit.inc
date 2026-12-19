/* All candidates are checked before any CPU-private storage is freed.
 * Included after the CPU registration retirement record declarations.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static void lqemu_cpu_mpu_report(bool rcu_joined)
{
    const char *setting = getenv("LASECSIMUL_LQEMU_ARM_MPU_RELEASE");
    bool requested = setting && !strcmp(setting, "1");
    const char *trace = getenv("LASECSIMUL_LQEMU_ARM_MPU_TRACE");
    if (!requested && !(trace && !strcmp(trace, "1"))) return;
    size_t bytes = 0;
    unsigned count = 0;
    bool supported = true;
    if (lq_cpu_unrealized) {
        for (unsigned i = 0; i < lq_cpu_unrealized->len; ++i) {
            CPUState *cpu = g_array_index(lq_cpu_unrealized, LqCpuUnrealized, i).cpu;
            size_t size = lqemu_arm_mpu_storage(cpu, false);
            if (size == SIZE_MAX) supported = false;
            else bytes += size;
            ++count;
        }
    } else {
        CPUState *cpu;
        CPU_FOREACH(cpu) {
            size_t size = lqemu_arm_mpu_storage(cpu, false);
            if (size == SIZE_MAX) supported = false;
            else bytes += size;
            ++count;
        }
    }
    if (!requested || !lq_cpu_unrealized || !rcu_joined || !supported) {
        fprintf(stderr, "[LQEMU] ARM MPU storage retained cpus=%u knownBytes=%zu supported=%u; retired CPU/RCU completion required\n",
                count, bytes, supported);
        return;
    }
    assert(bql_locked() && !first_cpu);
    size_t freed = 0;
    const char *probe = getenv("LASECSIMUL_LQEMU_ARM_MPU_SELFTEST");
    bool test = probe && !strcmp(probe, "1");
    for (unsigned i = 0; i < lq_cpu_unrealized->len; ++i) {
        CPUState *cpu = g_array_index(lq_cpu_unrealized, LqCpuUnrealized, i).cpu;
        freed += lqemu_arm_mpu_storage(cpu, true);
        assert(lqemu_arm_mpu_storage(cpu, false) == 0);
        if (test) assert(lqemu_arm_mpu_storage(cpu, true) == 0);
    }
    assert(freed == bytes);
    fprintf(stderr, "[LQEMU] ARM MPU storage released cpus=%u bytes=%zu remaining=0; CPU objects retained\n", count, freed);
    if (test) fprintf(stderr, "[LQEMU] ARM MPU repeated cleanup selftest passed\n");
}
