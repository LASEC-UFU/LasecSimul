/* Use original removers while the owner still has live TLB storage.
 * This frees list nodes only, not CPU/GDB state or the device tree.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static unsigned lq_debug_cpus, lq_debug_breakpoints, lq_debug_watchpoints;
static unsigned lq_debug_aliases;

static void lq_cpu_debug_clear(CPUState *cpu, unsigned *breakpoints, unsigned *watchpoints)
{
    CPUBreakpoint *bp;
    CPUWatchpoint *wp;
    *breakpoints = *watchpoints = 0;
    /* It may alias a node about to be freed. Never leave a dangling hit. */
    cpu->watchpoint_hit = NULL;
    while ((bp = QTAILQ_FIRST(&cpu->breakpoints))) {
        cpu_breakpoint_remove_by_ref(cpu, bp);
        ++*breakpoints;
    }
    while ((wp = QTAILQ_FIRST(&cpu->watchpoints))) {
        cpu_watchpoint_remove_by_ref(cpu, wp);
        ++*watchpoints;
    }
}

void lqemu_cpu_debug_cleanup(CPUState *cpu)
{
    const char *enabled = getenv("LASECSIMUL_LQEMU_CPU_DEBUG_RELEASE");
    if (!enabled || strcmp(enabled, "1") || !lqemu_cpu_debug_cleanup_ready()) return;
    if (lqemu_cpu_debug_target_aliases(cpu, false) < 0) {
        fprintf(stderr, "[LQEMU] CPU debug storage retained: unsupported target aliases\n");
        return;
    }
    assert(bql_locked() && current_cpu == cpu && qemu_cpu_is_self(cpu) && !cpu->running);
    assert(cpu->tb_jmp_cache && cpu_work_list_empty(cpu));
    const char *probe = getenv("LASECSIMUL_LQEMU_CPU_DEBUG_SELFTEST");
    bool test = probe && !strcmp(probe, "1");
    if (test) {
        const int flags[] = {BP_GDB, BP_CPU, 0};
        CPUWatchpoint *hit = NULL;
        for (unsigned i = 0; i < G_N_ELEMENTS(flags); ++i) {
            CPUBreakpoint *inserted = NULL;
            int bp = cpu_breakpoint_insert(cpu, 0x08000100 + i * 2, flags[i], &inserted);
            int wp = cpu_watchpoint_insert(cpu, 0x20000000 + i * 4, 4, flags[i] | BP_MEM_ACCESS, &hit);
            assert(!bp && !wp);
            if (flags[i] == BP_CPU) lqemu_cpu_debug_seed_target_aliases(cpu, inserted, hit);
        }
        cpu->watchpoint_hit = hit; /* Synthetic hit alias; no guest access claimed. */
        process_queued_cpu_work(cpu); /* Insertion may enqueue an exclusive TB flush. */
    }
    unsigned breakpoints, watchpoints;
    unsigned aliases = lqemu_cpu_debug_target_aliases(cpu, true);
    assert(lqemu_cpu_debug_target_aliases(cpu, false) == 0);
    lq_cpu_debug_clear(cpu, &breakpoints, &watchpoints);
    assert(QTAILQ_EMPTY(&cpu->breakpoints) && QTAILQ_EMPTY(&cpu->watchpoints) && !cpu->watchpoint_hit);
    assert(cpu_work_list_empty(cpu));
    ++lq_debug_cpus;
    lq_debug_breakpoints += breakpoints;
    lq_debug_watchpoints += watchpoints;
    lq_debug_aliases += aliases;
    fprintf(stderr, "[LQEMU] CPU debug storage retired breakpoints=%u watchpoints=%u aliases=%u hit=0 owner=1 tlbLive=1 pending=0\n",
            breakpoints, watchpoints, aliases);
    if (test) {
        int remaining_aliases = lqemu_cpu_debug_target_aliases(cpu, true);
        assert(remaining_aliases == 0);
        lq_cpu_debug_clear(cpu, &breakpoints, &watchpoints);
        assert(!breakpoints && !watchpoints && !cpu->watchpoint_hit && cpu_work_list_empty(cpu));
        fprintf(stderr, "[LQEMU] CPU debug repeated cleanup selftest passed\n");
    }
}

void lqemu_cpu_debug_report(void)
{
    const char *enabled = getenv("LASECSIMUL_LQEMU_CPU_DEBUG_RELEASE");
    const char *trace = getenv("LASECSIMUL_LQEMU_CPU_DEBUG_TRACE");
    if (!(enabled && !strcmp(enabled, "1")) && !(trace && !strcmp(trace, "1"))) return;
    bool locked = bql_locked();
    if (!locked) bql_lock();
    unsigned cpus = 0, breakpoints = 0, watchpoints = 0, hits = 0, aliases = 0, unsupported = 0;
    CPUState *cpu;
    CPU_FOREACH(cpu) {
        CPUBreakpoint *bp;
        CPUWatchpoint *wp;
        assert(!cpu->running);
        ++cpus;
        QTAILQ_FOREACH(bp, &cpu->breakpoints, entry) ++breakpoints;
        QTAILQ_FOREACH(wp, &cpu->watchpoints, entry) ++watchpoints;
        hits += cpu->watchpoint_hit != NULL;
        int target_aliases = lqemu_cpu_debug_target_aliases(cpu, false);
        if (target_aliases < 0) ++unsupported;
        else aliases += target_aliases;
    }
    fprintf(stderr, "[LQEMU] CPU debug storage observed cpus=%u retired=%u freedBreakpoints=%u freedWatchpoints=%u remainingBreakpoints=%u remainingWatchpoints=%u hits=%u clearedAliases=%u remainingAliases=%u unsupported=%u\n",
            cpus, lq_debug_cpus, lq_debug_breakpoints, lq_debug_watchpoints, breakpoints, watchpoints, hits, lq_debug_aliases, aliases, unsupported);
    if (!locked) bql_unlock();
}
