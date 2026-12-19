/* Clear borrowed target aliases before freeing CPU debug list nodes.
 * Only the permanently retired M-profile path is admitted here.
 * SPDX-License-Identifier: GPL-3.0-or-later */
int lqemu_cpu_debug_target_aliases(CPUState *cs, bool clear)
{
    CPUARMState *env = &ARM_CPU(cs)->env;
    if (!arm_feature(env, ARM_FEATURE_M) || arm_feature(env, ARM_FEATURE_V8)) return -1;
    unsigned count = 0;
    for (unsigned i = 0; i < G_N_ELEMENTS(env->cpu_breakpoint); ++i) {
        count += env->cpu_breakpoint[i] != NULL;
        count += env->cpu_watchpoint[i] != NULL;
        if (clear) {
            assert(bql_locked() && current_cpu == cs && qemu_cpu_is_self(cs) && !cs->running);
            env->cpu_breakpoint[i] = NULL;
            env->cpu_watchpoint[i] = NULL;
        }
    }
    return count;
}

void lqemu_cpu_debug_seed_target_aliases(CPUState *cs, CPUBreakpoint *bp, CPUWatchpoint *wp)
{
    CPUARMState *env = &ARM_CPU(cs)->env;
    assert(bp && wp && bql_locked() && current_cpu == cs && qemu_cpu_is_self(cs) && !cs->running);
    assert(lqemu_cpu_debug_target_aliases(cs, false) >= 0);
    for (unsigned i = 0; i < G_N_ELEMENTS(env->cpu_breakpoint); ++i) {
        if (!env->cpu_breakpoint[i] && !env->cpu_watchpoint[i]) {
            env->cpu_breakpoint[i] = bp;
            env->cpu_watchpoint[i] = wp;
            return;
        }
    }
    g_assert_not_reached();
}
