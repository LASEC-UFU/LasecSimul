/* Retire CPU-owned TCG tables before the final RCU drain. The CPU object,
 * guest RAM and translator contexts remain alive, but may not execute again.
 * SPDX-License-Identifier: GPL-3.0-or-later */
size_t lqemu_tcg_release_cpu_resources(void)
{
    const char *enabled = getenv("LASECSIMUL_LQEMU_CPU_TCG_RELEASE");
    if (!enabled || strcmp(enabled, "1") || !lqemu_tcg_release_requested()) return 0;
    const char *probe = getenv("LASECSIMUL_LQEMU_CPU_TCG_SELFTEST");
    bool test = probe && !strcmp(probe, "1");
    size_t bytes = 0;
    unsigned cpus = 0;
    CPUState *cpu;
    CPU_FOREACH(cpu) {
        if (!cpu->tb_jmp_cache) continue;
        assert(!cpu->running);
        bytes += sizeof(*cpu->tb_jmp_cache);
        for (unsigned i = 0; i < NB_MMU_MODES; ++i) {
            CPUTLBDescFast *fast = &cpu->neg.tlb.f[i];
            CPUTLBDesc *full = &cpu->neg.tlb.d[i];
            size_t entries = (fast->mask >> CPU_TLB_ENTRY_BITS) + 1;
            if (fast->table) bytes += entries * sizeof(*fast->table);
            if (full->fulltlb) bytes += entries * sizeof(*full->fulltlb);
        }
        tcg_exec_unrealizefn(cpu);
        assert(cpu->tb_jmp_cache == NULL);
        for (unsigned i = 0; i < NB_MMU_MODES; ++i) {
            cpu->neg.tlb.f[i].table = NULL;
            cpu->neg.tlb.f[i].mask = 0;
            cpu->neg.tlb.d[i].fulltlb = NULL;
        }
        if (test) tcg_exec_unrealizefn(cpu); // no second free, notifier removal or callback
        ++cpus;
    }
    fprintf(stderr, "[LQEMU] CPU TCG resources retired bytes=%zu cpus=%u; RCU drain required\n", bytes, cpus);
    if (test) fprintf(stderr, "[LQEMU] CPU TCG repeated cleanup selftest passed\n");
    return bytes;
}
