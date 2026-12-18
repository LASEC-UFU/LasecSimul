/* Rational timeline bridge for the existing TCG loop. New implementation.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Included after icount_cpu_clock(); QEMU's public ns boundary remains intact.
 * All authoritative clocks are LqClock values. Doubles below are projections
 * for legacy loop diagnostics and host-work metrics, never accumulated time. */
static bool icount_cpu_on_timeline(CPUState *cpu);
static void icount_update_locked(CPUState *cpu);
static int64_t lq_icount_counter_ns(int64_t count);
typedef struct LqPublishedClock { LqClock value; uint64_t generation; } LqPublishedClock;
static LqPublishedClock lq_cpu_clocks[ICOUNT_CPU_CLOCKS], lq_global_clock, lq_counter_clock;
static int64_t lq_counter_insns;
static uint64_t lq_rate_num = 25000, lq_rate_den = 1, lq_rate_generation;

static bool lq_icount_requested(void)
{
    static int selected = -1;
    int value = qatomic_read(&selected);
    if (value < 0) {
        const char *setting = getenv("LASECSIMUL_LQEMU_CLOCK");
        int desired = setting && !strcmp(setting, "rational");
        value = qatomic_cmpxchg(&selected, -1, desired);
        if (value < 0) {
            value = desired;
            if (desired) fprintf(stderr, "[LQEMU] clock=rational-ps\n");
        }
    }
    return value != 0;
}
static bool lq_icount_enabled(void) { return lq_icount_requested() && icount_enabled() == ICOUNT_PRECISE; }
static void lq_icount_require(bool ok)
{
    if (!ok) { fprintf(stderr, "[LQEMU] rational clock range/rate error\n"); abort(); }
}
static void lq_rate_read(uint64_t *num, uint64_t *den)
{
    uint64_t generation;
    do {
        generation = qatomic_load_acquire(&lq_rate_generation);
        if (generation & 1) continue;
        *num = qatomic_read(&lq_rate_num);
        *den = qatomic_read(&lq_rate_den);
    } while ((generation & 1) || generation != qatomic_load_acquire(&lq_rate_generation));
}
static LqClock lq_clock_read(const LqPublishedClock *storage)
{
    LqClock clock;
    uint64_t generation;
    do {
        generation = qatomic_load_acquire(&storage->generation);
        if (generation & 1) continue;
        clock.now_ps = qatomic_read(&storage->value.now_ps);
        clock.hz = qatomic_read(&storage->value.hz);
        clock.phase = qatomic_read(&storage->value.phase);
        clock.period_num = qatomic_read(&storage->value.period_num);
    } while ((generation & 1) || generation != qatomic_load_acquire(&storage->generation));
    uint64_t num, den;
    lq_rate_read(&num, &den);
    if (clock.period_num != num || clock.hz != den)
        lq_icount_require(lq_clock_init_ratio(&clock, clock.now_ps, num, den));
    return clock;
}
static void lq_clock_store(LqPublishedClock *storage, const LqClock *clock)
{
    /* The sole TCG thread publishes. QEMU can account executed instructions
     * from a clock getter, so do not rely only on its outer timer seqlock. */
    qatomic_fetch_add(&storage->generation, 1);
    qatomic_set(&storage->value.now_ps, clock->now_ps);
    qatomic_set(&storage->value.hz, clock->hz);
    qatomic_set(&storage->value.phase, clock->phase);
    qatomic_set(&storage->value.period_num, clock->period_num);
    qatomic_fetch_add(&storage->generation, 1);
}
static LqPublishedClock *lq_cpu_clock_storage(CPUState *cpu)
{
    return cpu->cpu_index >= 0 && cpu->cpu_index < ICOUNT_CPU_CLOCKS ? &lq_cpu_clocks[cpu->cpu_index] : &lq_global_clock;
}
static double lq_clock_projection(const LqClock *clock)
{
    return (double)clock->now_ps / 1000.0 + (double)clock->phase / (double)clock->hz / 1000.0;
}
static void lq_cpu_clock_store(CPUState *cpu, const LqClock *clock)
{
    lq_clock_store(lq_cpu_clock_storage(cpu), clock);
    *icount_cpu_clock(cpu) = lq_clock_projection(clock);
}
static double lq_icount_advance(CPUState *cpu, uint64_t count)
{
    LqClock clock = lq_clock_read(lq_cpu_clock_storage(cpu));
    double before = lq_clock_projection(&clock);
    lq_icount_require(lq_clock_advance(&clock, count));
    lq_cpu_clock_store(cpu, &clock);
    return lq_clock_projection(&clock) - before;
}
static void lq_icount_update_global(void)
{
    CPUState *cpu;
    LqClock global = lq_clock_read(&lq_global_clock), lowest = global;
    bool found = false;
    if (icount_speculating) return;
    CPU_FOREACH(cpu) {
        if (!icount_cpu_on_timeline(cpu)) continue;
        LqClock own = lq_clock_read(lq_cpu_clock_storage(cpu));
        if (lq_clock_compare(&own, &global) < 0) { own = global; lq_cpu_clock_store(cpu, &own); }
        if (!found || lq_clock_compare(&own, &lowest) < 0) { lowest = own; found = true; }
    }
    if (found && lq_clock_compare(&lowest, &global) > 0) global = lowest;
    lq_clock_store(&lq_global_clock, &global);
    icount_global_ns = lq_clock_projection(&global);
}
static LqTime lq_ns_ps(int64_t ns)
{
    if (ns <= 0) return 0;
    return ns >= (LQ_TIME_NEVER - 1) / 1000 ? LQ_TIME_NEVER - 1 : ns * 1000;
}
static int64_t lq_icount_cpu_budget(CPUState *cpu, int64_t deadline_ns)
{
    CPUState *other;
    seqlock_write_lock(&timers_state.vm_clock_seqlock, &timers_state.vm_clock_lock);
    lq_icount_update_global();
    LqClock global = lq_clock_read(&lq_global_clock), own = lq_clock_read(lq_cpu_clock_storage(cpu));
    if (lq_clock_compare(&own, &global) < 0) { own = global; lq_cpu_clock_store(cpu, &own); }
    /* The deadline is relative to the integer ns returned by QEMU's timer
     * clock, not to an unrounded projection plus that relative interval. */
    int64_t global_ns = global.now_ps / 1000;
    LqTime until = lq_ns_ps(deadline_ns > INT64_MAX - global_ns ? INT64_MAX : global_ns + deadline_ns);
    bool others = false;
    CPU_FOREACH(other) if (other != cpu && icount_cpu_on_timeline(other)) others = true;
    if (others) {
        double quantum = global_ns < icount_close_until_ns ? ICOUNT_CPU_WAKE_QUANTUM_NS : icount_cpu_quantum_ns();
        LqTime quantum_ps = quantum >= (double)(LQ_TIME_NEVER / 1000) ? LQ_TIME_NEVER - 1 : (LqTime)llround(quantum * 1000.0);
        LqTime cap = quantum_ps >= LQ_TIME_NEVER - global.now_ps ? LQ_TIME_NEVER - 1 : global.now_ps + quantum_ps;
        if (cap < until) until = cap;
    }
    int64_t sync = vnext_b_lockstep_sync_limit_ns(cpu);
    if (sync > 0) {
        LqTime at = lq_ns_ps(sync - qatomic_read_i64(&timers_state.qemu_icount_bias));
        if (at < until) until = at;
    }
    uint64_t cycles = lq_clock_cycles_to(&own, until);
    if (cpu->cpu_index >= 0 && cpu->cpu_index < ICOUNT_CPU_CLOCKS)
        qatomic_set(&icount_cpu_waiting[cpu->cpu_index], !cycles && lq_clock_compare(&own, &global) > 0);
    seqlock_write_unlock(&timers_state.vm_clock_seqlock, &timers_state.vm_clock_lock);
    return cycles > INT64_MAX ? INT64_MAX : (int64_t)cycles;
}
static bool lq_icount_cpu_waits(CPUState *cpu)
{
    bool waits;
    unsigned sequence;
    do {
        sequence = seqlock_read_begin(&timers_state.vm_clock_seqlock);
        LqClock own = lq_clock_read(lq_cpu_clock_storage(cpu));
        CPUState *other;
        waits = false;
        CPU_FOREACH(other) {
            if (other == cpu || !icount_cpu_on_timeline(other)) continue;
            LqClock clock = lq_clock_read(lq_cpu_clock_storage(other));
            if (lq_clock_compare(&clock, &own) < 0) { waits = true; break; }
        }
    } while (seqlock_read_retry(&timers_state.vm_clock_seqlock, sequence));
    return waits;
}
static int64_t lq_icount_ns(CPUState *cpu, uint64_t extra)
{
    LqClock clock = lq_clock_read(cpu ? lq_cpu_clock_storage(cpu) : &lq_global_clock);
    lq_icount_require(lq_clock_advance(&clock, extra));
    return clock.now_ps / 1000;
}
static int64_t lq_icount_before(CPUState *cpu, int64_t ns)
{
    LqClock clock = lq_clock_read(lq_cpu_clock_storage(cpu));
    lq_icount_require(lq_clock_advance(&clock, icount_get_executed(cpu)));
    uint64_t count = lq_clock_budget_before(&clock, lq_ns_ps(ns - qatomic_read_i64(&timers_state.qemu_icount_bias)));
    return count > INT64_MAX ? INT64_MAX : (int64_t)count;
}
static uint64_t lq_gcd(uint64_t a, uint64_t b) { while (b) { uint64_t r = a % b; a = b; b = r; } return a; }
static void lq_icount_set_rate(double period_ps, double dilation)
{
    seqlock_write_lock(&timers_state.vm_clock_seqlock, &timers_state.vm_clock_lock);
    /* RCC changes occur in the running vCPU; the real-time controller changes
     * dilation only at a held release, with no instruction budget in flight. */
    if (current_cpu && current_cpu->running && current_cpu->neg.can_do_io) icount_update_locked(current_cpu);
    lq_icount_counter_ns(qatomic_read_i64(&timers_state.qemu_icount));
    if (period_ps > 0) icount_cpu_ps_per_inst = period_ps;
    if (dilation >= 1.0) icount_time_dilation = dilation;
    ps_per_inst = icount_cpu_ps_per_inst * icount_time_dilation;
    lq_icount_require(isfinite(ps_per_inst) && icount_cpu_ps_per_inst >= 1.0 && icount_time_dilation <= 1000.0);
    uint64_t hz = (uint64_t)llround(1e12 / icount_cpu_ps_per_inst);
    uint64_t numerator = UINT64_C(1000) * (uint64_t)llround(icount_time_dilation * 1e9);
    uint64_t common = lq_gcd(numerator, hz);
    lq_icount_require(hz && common);
    numerator /= common; hz /= common;
    LqClock check;
    lq_icount_require(lq_clock_init_ratio(&check, 0, numerator, hz));
    qatomic_fetch_add(&lq_rate_generation, 1);
    qatomic_set(&lq_rate_num, numerator); qatomic_set(&lq_rate_den, hz);
    qatomic_fetch_add(&lq_rate_generation, 1);
    seqlock_write_unlock(&timers_state.vm_clock_seqlock, &timers_state.vm_clock_lock);
}
static int64_t lq_icount_counter_ns(int64_t count)
{
    lq_icount_require(count >= lq_counter_insns);
    LqClock clock = lq_clock_read(&lq_counter_clock);
    lq_icount_require(lq_clock_advance(&clock, count - lq_counter_insns));
    lq_clock_store(&lq_counter_clock, &clock); lq_counter_insns = count;
    return clock.now_ps / 1000;
}
static int64_t lq_icount_round_ns(int64_t ns)
{
    if (ns <= 0) return 0;
    LqClock rate = lq_clock_read(&lq_global_clock);
    lq_icount_require(lq_clock_init_ratio(&rate, 0, rate.period_num, rate.hz));
    uint64_t count = lq_clock_cycles_to(&rate, lq_ns_ps(ns));
    return count > INT64_MAX ? INT64_MAX : (int64_t)count;
}
