/* One ARMv7-M library instance on the Core's owner fiber. Default disabled.
 * Retains native board/MMIO and lockstep; not the public LqCpuEngine table.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "target/arm/cpu.h"
#include "qemu/main-loop.h"
#include "qemu/timer.h"
#include "sysemu/cpu-timers.h"
#include "sysemu/runstate.h"
#include "sysemu/replay.h"
#include "lasecsimul/lqemu_inproc.h"
#include "lasecsimul/vnext_b.h"
#include "arm_events.h"
#include "arm_systick.h"
#include "clock_idle.h"
#include "module_runner.h"

static struct {
    CPUState *cpu;
    LqTcgHostIo io;
    LqTcgArmRunner runner;
    LqTcgArmSystick systick;
    LqEvents queue;
    LqEvent *slots[1];
    LqClock clock;
    QEMUTimer *sentinel;
    int owner;
    unsigned native_depth;
    size_t dispatch_limit, dispatched;
    bool dispatching;
    LqTcgClockSample dispatch_sample;
    bool dispatch_sample_valid;
    int64_t bias;
    uint64_t slices, instructions, events, idle_cycles, native_dispatches, changes;
    uint64_t forwarded;
    uint64_t zero_runs, zero_halted, pre_stops;
    uint64_t finished, retained_finishes;
    bool process_ready, retained_finish;
    uint64_t owned_idles, retained_idles;
    bool retained_idle;
    bool retained_rearm_exit;
    uint64_t rearm_bounds, rearm_exits, retracted_slots;
    uint64_t owner_rearms;
    bool trace_runs;
    unsigned traced_runs;
    struct { uint32_t start_pc, end_pc; uint64_t granted, slots, instructions, retracted, rearm;
             int exception; bool halted; } run_trace[64];
    bool profile;
    struct { uint64_t run, tcg, idle, dispatch, capture, budget, runs, idles, dispatches, captures; } perf;
    bool ready, stopped;
} module;

int tcg_cpu_exec(CPUState *cpu);
void lq_retained_start_warp_timer(void);
void __real_icount_set_ps_per_inst(double);
void __wrap_icount_set_ps_per_inst(double);
void __real_icount_set_time_dilation(double);
void __wrap_icount_set_time_dilation(double);

static bool wanted(void)
{
    static int enabled = -1;
    int value = qatomic_read(&enabled);
    if (value < 0) {
        const char *v = getenv("LASECSIMUL_LQEMU_OWNED_RUNNER");
        value = v && !strcmp(v, "1");
        qatomic_cmpxchg(&enabled, -1, value);
    }
    return value != 0;
}
static void module_log(const char *format, ...) G_GNUC_PRINTF(1, 2);
static void module_log(const char *format, ...)
{
    char message[1024];
    va_list args;va_start(args, format);vsnprintf(message, sizeof(message), format, args);va_end(args);
#ifdef _WIN32
    DWORD written;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), message, (DWORD)strlen(message), &written, NULL);
#endif
    fputs(message, stderr);fflush(stderr);
}
static void fail(const char *where, int status)
{
    module_log("[LQEMU_OWNED] refused at %s status=%d\n", where, status);
    abort();
}
static int64_t profile_begin(void)
{
    return module.profile ? g_get_monotonic_time() : 0;
}
static void profile_end(uint64_t *total, int64_t before)
{
    if (module.profile) *total += g_get_monotonic_time() - before;
}
void lq_tcg_module_trace_clock(void)
{
    LqTcgClockSample sample = {0};
    int status = lq_tcg_clock_capture(current_cpu, &sample);
    module_log("[LQEMU_CLOCK_TRACE] status=%d bias=%" PRId64 " own=%" PRId64
        " phase=%" PRIu64 " hz=%" PRIu64 " num=%" PRIu64 " global=%" PRId64
        " globalPhase=%" PRIu64 " halted=%d\n", status, sample.bias_ns, sample.own.now_ps,
        sample.own.phase, sample.own.hz, sample.own.period_num, sample.global.now_ps,
        sample.global.phase, current_cpu ? current_cpu->halted : -1);
}
static int profiled_execute(CPUState *cpu)
{
    int64_t before = profile_begin();
    int result = tcg_cpu_exec(cpu);
    profile_end(&module.perf.tcg, before);
    return result;
}
static uint32_t read_host(void *o, uint32_t a, unsigned s, uint64_t c, LqMmioResult *r)
{
    fail("unmapped host read", -ENOTSUP);return 0;
}
static void write_host(void *o, uint32_t a, uint32_t v, unsigned s, uint64_t c, LqMmioResult *r)
{
    fail("unmapped host write", -ENOTSUP);
}
static int sample_clock(CPUState *cpu, LqClock *out, bool publish)
{
    LqTcgClockSample sample;
    int64_t before = profile_begin();
    int status = publish ? lq_tcg_clock_publish_completed_sample(cpu, &sample) :
                           lq_tcg_clock_capture(cpu, &sample);
    profile_end(&module.perf.capture, before);
    if (module.profile) ++module.perf.captures;
    if (status) return status;
    if (sample.mode != LQ_TCG_CLOCK_RATIONAL || sample.bias_ns != module.bias) return -EXDEV;
    module.dispatch_sample = sample;
    module.dispatch_sample_valid = true;
    *out = sample.own;
    return 0;
}
static int refresh(void *opaque, CPUState *cpu, LqClock *out)
{
    return sample_clock(cpu, out, true);
}
static int prepare(void *opaque, CPUState *cpu, LqClock *out)
{
    return sample_clock(cpu, out, false);
}
static int64_t timer_now(void *opaque)
{
    if (module.queue.running) return module.queue.now / 1000 + module.bias;
    if (module.native_depth || qatomic_read(&module.cpu->running)) return qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    return module.queue.now / 1000 + module.bias;
}
static int timer_edge(void *opaque, int64_t expires, LqTime *out)
{
    int64_t ns;
    if (__builtin_sub_overflow(expires, module.bias, &ns) || ns < 0 ||
        ns >= LQ_TIME_NEVER / 1000) return -ERANGE;
    *out = MAX(ns * 1000, module.queue.now);
    return 0;
}
static void timer_failed(void *opaque, int status) { fail("SysTick route", status); }
static void rearm(bool force)
{
    LqTime next = lq_events_next(&module.queue);
    if (next == LQ_TIME_NEVER) {timer_del(module.sentinel);return;}
    int64_t ns = next / 1000 + (next % 1000 != 0), absolute;
    if (__builtin_add_overflow(ns, module.bias, &absolute) || absolute < 0) fail("sentinel range", -ERANGE);
    if (force || !timer_pending(module.sentinel) || timer_expire_time_ns(module.sentinel) != absolute)
        timer_mod(module.sentinel, absolute);
}
static size_t drain(LqTime edge)
{
    if (edge < module.queue.now) return 0;
    size_t fired = 0, limit = module.dispatching ? module.dispatch_limit - module.dispatched : 65536;
    LqEventStatus status = lq_events_run(&module.queue, edge, limit, &fired);
    if (status != LQ_EVENT_OK) fail("merged event dispatch", status);
    module.events += fired;
    if (module.dispatching) module.dispatched += fired;
    rearm(false);
    return fired;
}
static void sentinel_tick(void *opaque)
{
    LqTcgClockSample sample;
    int status = lq_tcg_clock_capture(module.cpu, &sample);
    if (status) fail("sentinel clock", status);
    LqTime next = lq_events_next(&module.queue);
    if (next != LQ_TIME_NEVER && next <= sample.global.now_ps) drain(next);
    else rearm(false);
}
bool lq_tcg_module_timer_allowed(bool virtual_clock)
{
    if (!virtual_clock || !qatomic_read(&module.ready)) return true;
    if (qemu_get_thread_id() == module.owner && bql_locked()) return true;
    lqemu_inproc_kicked();
    return false;
}
CPUState *lq_tcg_module_owner_for_timer(void *timer)
{
    if (!qatomic_read(&module.ready) || qemu_get_thread_id() == module.owner) return NULL;
    g_assert(bql_locked());
    if (timer != module.systick.route.timer) return NULL;
    ++module.forwarded;
    return module.cpu;
}
void lq_tcg_module_before_timer(int64_t expires, bool virtual_clock)
{
    if (!virtual_clock || !qatomic_read(&module.ready)) return;
    int64_t raw;
    if (__builtin_sub_overflow(expires, module.bias, &raw) || raw < 0 || raw >= LQ_TIME_NEVER / 1000)
        fail("native callback timestamp", -ERANGE);
    LqTime edge = raw * 1000;
    if (edge > 0 && lq_events_next(&module.queue) < edge) drain(edge - 1);
    ++module.native_depth;
}
void lq_tcg_module_after_timer(bool virtual_clock)
{
    if (!virtual_clock || !qatomic_read(&module.ready)) return;
    g_assert(module.native_depth);--module.native_depth;
}
static LqEventStatus merged_dispatch(void *opaque, LqEvents *q, LqTime edge, size_t limit, size_t *fired)
{
    int64_t before = profile_begin();
    int status = 0;
    g_assert(module.dispatch_sample_valid);
    LqTcgClockSample sample = module.dispatch_sample;
    bool sampled = true;
    module.dispatch_sample_valid = false;
    g_assert(!module.dispatching);
    module.dispatching = true;module.dispatch_limit = limit;module.dispatched = 0;
    if (qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL)) {++module.native_dispatches;sampled = false;}
    /* No callback and no BQL release: publication's snapshot is still current.
     * Recapture after any native callback, which may reset/change CPU clocks. */
    status = sampled ? 0 : lq_tcg_clock_capture(module.cpu, &sample);
    if (status) fail("dispatch clock", status);
    drain(MIN(edge, sample.global.now_ps));
    *fired = module.dispatched;module.dispatching = false;
    profile_end(&module.perf.dispatch, before);
    if (module.profile) ++module.perf.dispatches;
    return vnext_b_lockstep_hold() || module.cpu->stop || module.cpu->stopped ? LQ_EVENT_STOPPED : LQ_EVENT_OK;
}
static void changed(void *opaque)
{
    rearm(true);
    if (qatomic_read(&module.cpu->running)) lq_tcg_arm_runner_request_exit(&module.runner);
}
static void init(CPUState *cpu)
{
    if (!lqemu_inproc_fiber_mode() || cpu != first_cpu || CPU_NEXT(cpu)) fail("owner topology", -ENOTSUP);
    LqTcgClockSample sample;
    int status = lq_tcg_clock_capture(cpu, &sample);
    if (status || sample.mode != LQ_TCG_CLOCK_RATIONAL) fail("rational clock required", status ? status : -ENOTSUP);
    module.cpu = cpu;module.bias = sample.bias_ns;module.clock = sample.own;module.owner = qemu_get_thread_id();
    const char *profiling = getenv("LASECSIMUL_LQEMU_OWNED_PROFILE");
    module.profile = profiling && !strcmp(profiling, "1");
    const char *retained_finish = getenv("LASECSIMUL_LQEMU_RETAINED_FINISH");
    module.retained_finish = retained_finish && !strcmp(retained_finish, "1");
    const char *retained_idle = getenv("LASECSIMUL_LQEMU_RETAINED_IDLE");
    module.retained_idle = retained_idle && !strcmp(retained_idle, "1");
    const char *retained_rearm = getenv("LASECSIMUL_LQEMU_RETAINED_REARM_EXIT");
    module.retained_rearm_exit = retained_rearm && !strcmp(retained_rearm, "1");
    const char *trace_runs = getenv("LASECSIMUL_LQEMU_RUN_TRACE");
    module.trace_runs = trace_runs && !strcmp(trace_runs, "1");
    LqTime edge;
    if (!lq_clock_edge(&module.clock, 0, &edge) || !lq_events_init(&module.queue, module.slots, 1, edge)) fail("queue", -ERANGE);
    LqCpuHost host = {NULL, read_host, write_host};
    if (!lq_tcg_host_io_init(&module.io, cpu, &host)) fail("host IO", -EINVAL);
    status = lq_tcg_arm_runner_init(&module.runner, &module.io);
    if (status) fail("ARM runner", status);
    lq_tcg_arm_systick_init(&module.systick);
    module.sentinel = timer_new_ns(QEMU_CLOCK_VIRTUAL, sentinel_tick, NULL);
    LqTcgPtimerHost timers = {&module.queue, NULL, timer_now, timer_edge, timer_failed, 0, changed};
    status = lq_tcg_arm_systick_bind(&module.systick, cpu, &timers);
    if (status) fail("SysTick bind", status);
    qatomic_store_release(&module.ready, true);
    rearm(false);
    module_log("[LQEMU_OWNED] attached owner=%d clock=rational SysTick=Core\n", qemu_get_thread_id());
}
int lq_tcg_module_exec(CPUState *cpu)
{
    if (!wanted()) return tcg_cpu_exec(cpu);
    if (module.stopped) fail("execution after detach", -EINVAL);
    if (!qatomic_read(&module.ready)) {bql_lock();init(cpu);bql_unlock();}
    int64_t before = profile_begin();
    if (cpu != module.cpu) fail("CPU identity", -EXDEV);
    g_assert(!module.process_ready);
    bool began_halted = cpu->halted;
    int trace = module.trace_runs && module.traced_runs < G_N_ELEMENTS(module.run_trace) &&
                module.clock.now_ps >= INT64_C(700000000000) ? (int)module.traced_runs++ : -1;
    uint64_t rearm_before = trace >= 0 ? module.rearm_bounds + module.rearm_exits : 0;
    if (trace >= 0) module.run_trace[trace].start_pc = ARM_CPU(cpu)->env.regs[15];
    LqTcgArmEventResult result = {0};
    LqTcgArmEventHooks hooks = {.refresh = refresh, .dispatch = merged_dispatch,
        .budget_profile_us = module.profile ? &module.perf.budget : NULL, .prepare = prepare};
    int status = lq_tcg_arm_run_events_hooked(&module.runner, &module.queue, &module.clock,
        UINT64_MAX, 65536, module.profile ? profiled_execute : tcg_cpu_exec, &hooks, &result);
    bool held = result.queue_status == LQ_EVENT_STOPPED && (vnext_b_lockstep_hold() || cpu->stop || cpu->stopped);
    if (status < 0 || result.clock_status || (result.queue_status != LQ_EVENT_OK && !held) ||
        result.time_exhausted || result.counter_exhausted || (!result.ran && !held))
        fail("execution slice", status < 0 ? status : result.clock_status ? result.clock_status : -ERANGE);
    ++module.slices;
    if (!result.ran) ++module.pre_stops;
    else if (!result.run.result.instructions) {++module.zero_runs;if (began_halted) ++module.zero_halted;}
    profile_end(&module.perf.run, before);
    if (module.profile) ++module.perf.runs;
    module.process_ready = true;
    if (!result.ran) return EXCP_INTERRUPT;
    if (trace >= 0) {
        module.run_trace[trace].end_pc = result.run.result.pc;
        module.run_trace[trace].granted = result.run.native.granted;
        module.run_trace[trace].slots = result.run.native.slots;
        module.run_trace[trace].instructions = result.run.native.instructions;
        module.run_trace[trace].retracted = result.run.native.retracted;
        module.run_trace[trace].rearm = module.rearm_bounds + module.rearm_exits - rearm_before;
        module.run_trace[trace].exception = result.run.native.exception;
        module.run_trace[trace].halted = cpu->halted;
    }
    module.instructions += result.run.result.instructions;
    module.retracted_slots += MIN(result.run.native.retracted, UINT64_MAX - module.retracted_slots);
    return result.run.native.exception;
}
bool lq_tcg_module_process_data(CPUState *cpu)
{
    if (!qatomic_read(&module.ready)) return false;
    g_assert(cpu == module.cpu && current_cpu == cpu && qemu_cpu_is_self(cpu));
    g_assert(!bql_locked() && !qatomic_read(&cpu->running) && !module.io.active);
    g_assert(module.process_ready && icount_enabled() == ICOUNT_PRECISE && replay_mode == REPLAY_MODE_NONE);
    /* The prepared runner already flushed every executed instruction before
     * clock capture and event dispatch. There is no second instruction delta
     * to publish. This pairing is private to the single-CPU owned module. */
    g_assert(cpu->icount_budget >= 0 && cpu->icount_extra >= 0 &&
        (uint64_t)cpu->icount_budget == (uint64_t)cpu->neg.icount_decr.u16.low + cpu->icount_extra);
    module.process_ready = false;
    if (module.retained_finish) {++module.retained_finishes;return false;}
    cpu->icount_budget = cpu->icount_extra = 0;
    cpu->neg.icount_decr.u16.low = 0;
    replay_account_executed_instructions();
    replay_mutex_unlock();
    ++module.finished;
    return true;
}
static bool module_idle(void)
{
    if (!qatomic_read(&module.ready)) return false;
    g_assert(bql_locked() && current_cpu == module.cpu && qemu_cpu_is_self(module.cpu));
    if (!runstate_is_running() || module.cpu->stop || module.cpu->stopped ||
        !module.cpu->halted || cpu_has_work(module.cpu) ||
        vnext_b_lockstep_hold() || vnext_b_lockstep_sync_pending()) return false;
    if (qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL)) {++module.native_dispatches;return true;}
    if (!module.retained_idle) {
        LqTcgIdleStep step;
        int status = lq_tcg_clock_idle_next(module.cpu, lq_events_next(&module.queue), module.queue.now,
                                           module.bias, UINT64_MAX - module.io.cycles, &step);
        ++module.owned_idles;
        if (status == -ENOENT) return false;
        if (status) fail("next idle transaction", status);
        module.clock = step.clock;module.io.cycles += step.cycles;module.idle_cycles += step.cycles;
        bool fired = false;
        if (step.native) {
            fired = qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL);
            if (!fired && step.native_due_now) fail("non-owner native timer list", -ENOTSUP);
            if (fired) ++module.native_dispatches;
        }
        size_t count = drain(MAX(step.edge, module.queue.now));
        return fired || count != 0;
    }
    ++module.retained_idles;
    LqTcgClockSample sample;
    int status = lq_tcg_clock_capture(module.cpu, &sample);
    if (status) fail("idle capture", status);
    LqTime own_edge;
    if (sample.mode != LQ_TCG_CLOCK_RATIONAL || sample.bias_ns != module.bias ||
        !lq_clock_edge(&sample.own, 0, &own_edge) || own_edge < module.queue.now)
        fail("idle clock", -ERANGE);
    module.clock = sample.own;
    int64_t due = qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL, QEMU_TIMER_ATTR_ALL);
    LqTime native = LQ_TIME_NEVER;
    if (due >= 0) {
        int64_t absolute, raw;
        if (__builtin_add_overflow(sample.reported_global_ns, due, &absolute) ||
            __builtin_sub_overflow(absolute, module.bias, &raw) || raw < 0 || raw >= LQ_TIME_NEVER / 1000)
            fail("native deadline", -ERANGE);
        native = raw * 1000;
    }
    LqTime next = MIN(native, lq_events_next(&module.queue));
    if (next == LQ_TIME_NEVER) return false;
    LqTime current;
    if (!lq_clock_edge(&module.clock, 0, &current)) fail("idle edge", -ERANGE);
    if (next > sample.global.now_ps) {
        LqClock after = module.clock;
        uint64_t cycles = lq_clock_cycles_to(&after, next);
        if (cycles > UINT64_MAX - module.io.cycles || !lq_clock_advance(&after, cycles)) fail("idle range", -ERANGE);
        status = native <= next ? lq_tcg_clock_idle_native(module.cpu, &module.clock, &after, next, true) :
                                  lq_tcg_clock_idle(module.cpu, &module.clock, &after, next, true);
        if (status) fail("idle publication", status);
        module.clock = after;module.io.cycles += cycles;module.idle_cycles += cycles;
        current = next;
    }
    bool fired = false;
    if (native <= current) {
        fired = qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL);
        if (!fired && due == 0) fail("non-owner native timer list", -ENOTSUP);
        if (fired) ++module.native_dispatches;
    }
    size_t count = drain(MAX(current, module.queue.now));
    return fired || count != 0;
}
bool lq_tcg_module_idle(void)
{
    int64_t before = profile_begin();
    bool result = module_idle();
    profile_end(&module.perf.idle, before);
    if (module.profile) ++module.perf.idles;
    return result;
}
bool lq_tcg_module_stop(void)
{
    if (!qatomic_read(&module.ready)) return true;
    g_assert(bql_locked() && qemu_cpu_is_self(module.cpu));
    if (!lq_tcg_exit_gate_close(&module.runner.exit_gate)) return false;
    if (!lq_tcg_exit_gate_detach(&module.runner.exit_gate)) fail("request exit detach", -EBUSY);
    int status = lq_tcg_arm_systick_unbind(&module.systick);
    if (status || module.queue.count || module.queue.reserved) fail("owner detach", status ? status : -EINVAL);
    timer_free(module.sentinel);module.sentinel = NULL;
    qatomic_store_release(&module.ready, false);module.stopped = true;
    module_log("[LQEMU_OWNED] detached owner=%d slices=%" PRIu64 " instructions=%" PRIu64
        " events=%" PRIu64 " idle=%" PRIu64 " native=%" PRIu64 " rates=%" PRIu64 " forwarded=%" PRIu64 " bindings=0\n",
        qemu_get_thread_id(), module.slices, module.instructions, module.events, module.idle_cycles, module.native_dispatches, module.changes, module.forwarded);
    module_log("[LQEMU_RUN_COUNTS] zero=%" PRIu64 " zeroHalted=%" PRIu64 " preStopped=%" PRIu64 "\n",
               module.zero_runs, module.zero_halted, module.pre_stops);
    module_log("[LQEMU_FINISH] owned=%" PRIu64 " retained=%" PRIu64 "\n", module.finished, module.retained_finishes);
    module_log("[LQEMU_IDLE] owned=%" PRIu64 " retained=%" PRIu64 "\n", module.owned_idles, module.retained_idles);
    module_log("[LQEMU_REARM] bounded=%" PRIu64 " exits=%" PRIu64 " retracted=%" PRIu64 "\n",
               module.rearm_bounds, module.rearm_exits, module.retracted_slots);
    module_log("[LQEMU_OWNER_REARM] consumed=%" PRIu64 "\n", module.owner_rearms);
    for (unsigned i = 0; i < module.traced_runs; ++i) {
        module_log("[LQEMU_RUN_TRACE] pc0=%x pc1=%x granted=%" PRIu64 " slots=%" PRIu64
            " instructions=%" PRIu64 " retracted=%" PRIu64 " rearm=%" PRIu64 " exception=%d halted=%d\n",
            module.run_trace[i].start_pc, module.run_trace[i].end_pc, module.run_trace[i].granted,
            module.run_trace[i].slots, module.run_trace[i].instructions, module.run_trace[i].retracted,
            module.run_trace[i].rearm, module.run_trace[i].exception, module.run_trace[i].halted);
    }
    if (module.profile) module_log("[LQEMU_BUDGET_PROFILE] us=%" PRIu64 "\n", module.perf.budget);
    if (module.profile) module_log("[LQEMU_PROFILE] runUs=%" PRIu64 " tcgUs=%" PRIu64
        " idleUs=%" PRIu64 " dispatchUs=%" PRIu64 " captureUs=%" PRIu64
        " runs=%" PRIu64 " idles=%" PRIu64 " dispatches=%" PRIu64 " captures=%" PRIu64 "\n",
        module.perf.run, module.perf.tcg, module.perf.idle, module.perf.dispatch, module.perf.capture,
        module.perf.runs, module.perf.idles, module.perf.dispatches, module.perf.captures);
    return true;
}
static bool bound_native_rearm(void)
{
    CPUState *cpu = module.cpu;
    if (module.retained_rearm_exit || !module.io.active || current_cpu != cpu ||
        !bql_locked() || !cpu->neg.can_do_io || icount_enabled() != ICOUNT_PRECISE ||
        replay_mode != REPLAY_MODE_NONE) return false;
    int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    int64_t due = qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL, QEMU_TIMER_ATTR_ALL);
    int64_t absolute, raw;
    if (due < 0 || __builtin_add_overflow(now, due, &absolute) ||
        __builtin_sub_overflow(absolute, module.bias, &raw) || raw < 0 || raw >= LQ_TIME_NEVER / 1000)
        return false;
    int64_t before = due ? icount_cpu_insns_until(cpu, absolute) : 0;
    if (before < 0) return false;
    /* For a strictly future deadline, ceil(cycles to it) is exactly one more
     * than the allowance strictly before it. A due-now event permits no new
     * instruction. The current IO instruction is already accounted. */
    uint64_t limit = due ? (uint64_t)before + 1 : 0;
    return lq_tcg_host_io_limit_remaining(&module.io, limit);
}
bool lq_tcg_module_timer_rearm(bool main_virtual_list, bool callbacks_running)
{
    if (!main_virtual_list || callbacks_running || !qatomic_read(&module.ready) ||
        qemu_get_thread_id() != module.owner || !qatomic_read(&module.cpu->running)) return false;
    if (!bound_native_rearm()) return false;
    /* The owner will stop at the new horizon and dispatch this queue under
     * BQL. The retained notifier would redundantly kick the same CPU out of
     * execution. All queue entries and already pending exit/stop flags remain. */
    ++module.rearm_bounds;++module.owner_rearms;
    return true;
}
void icount_start_warp_timer(void)
{
    if (!qatomic_read(&module.ready)) {lq_retained_start_warp_timer();return;}
    if (qemu_get_thread_id() != module.owner) lqemu_inproc_kicked();
    else if (qatomic_read(&module.cpu->running)) {
        if (bound_native_rearm()) ++module.rearm_bounds;
        else {++module.rearm_exits;lq_tcg_arm_runner_request_exit(&module.runner);}
    }
}
static void rate_changed(void)
{
    if (!qatomic_read(&module.ready)) return;
    qatomic_inc(&module.changes);
    if (qemu_get_thread_id() == module.owner && qatomic_read(&module.cpu->running)) lq_tcg_arm_runner_request_exit(&module.runner);
    else lqemu_inproc_kicked();
}
void __wrap_icount_set_ps_per_inst(double value) {__real_icount_set_ps_per_inst(value);rate_changed();}
void __wrap_icount_set_time_dilation(double value) {__real_icount_set_time_dilation(value);rate_changed();}
