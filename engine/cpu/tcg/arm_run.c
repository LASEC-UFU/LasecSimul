/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "target/arm/cpu.h"
#include "exec/breakpoint.h"
#include "qemu/main-loop.h"
#include "arm_run.h"

static bool owner(CPUState *cpu)
{
    return cpu && current_cpu == cpu && qemu_cpu_is_self(cpu);
}

int lq_tcg_arm_runner_init(LqTcgArmRunner *runner, LqTcgHostIo *io)
{
    if (!runner || !io || !owner(io->cpu) || !bql_locked() ||
        qatomic_read(&io->cpu->running) || io->active) {
        return -EINVAL;
    }
    CPUState *cpu = io->cpu;
    if (!object_dynamic_cast(OBJECT(cpu), TYPE_ARM_CPU)) {
        return -ENOTSUP;
    }
    CPUARMState *env = &ARM_CPU(cpu)->env;
    if (!arm_feature(env, ARM_FEATURE_M) || !arm_feature(env, ARM_FEATURE_V7) ||
        !arm_feature(env, ARM_FEATURE_M_MAIN) || arm_feature(env, ARM_FEATURE_V8) ||
        !env->nvic) {
        return -ENOTSUP;
    }
    *runner = (LqTcgArmRunner) {.io = io};
    bool ready = lq_tcg_exit_gate_init(&runner->exit_gate, cpu, &runner->exit_requested);
    g_assert(ready);
    return 0;
}

bool lq_tcg_arm_runner_request_exit(LqTcgArmRunner *runner)
{
    return runner && lq_tcg_exit_gate_request(&runner->exit_gate);
}

static int run_prepared(LqTcgArmRunner *runner, uint64_t limit,
                       int (*execute)(CPUState *), LqTcgArmCompletion complete, void *opaque,
                       LqTcgArmRunResult *result)
{
    if (!runner || !runner->io || !result || !owner(runner->io->cpu) ||
        bql_locked()) {
        return -EINVAL;
    }
    LqTcgPreparedResult native;
    if (!lq_tcg_host_run_prepared(runner->io, limit, execute, &native)) {
        return -EINVAL;
    }
    CPUState *cpu = runner->io->cpu;
    bql_lock();
    ARMCPU *arm = ARM_CPU(cpu);
    LqTcgArmRunResult answer = {
        .native = native,
        .result = {.cycles = native.slots, .instructions = native.instructions,
                   .pc = arm->env.regs[15]},
        .has_stop = true,
    };
    bool known = native.exception == EXCP_INTERRUPT || native.exception == EXCP_HLT ||
                 native.exception == EXCP_HALTED || native.exception == EXCP_DEBUG ||
                 native.exception == EXCP_YIELD;
    if (!known) {
        answer.has_stop = false;
    } else if (arm->power_state == PSCI_OFF) {
        answer.result.stop = LQ_STOP_FAULT;
    } else if (native.exception == EXCP_DEBUG) {
        if (cpu->watchpoint_hit) {
            answer.result.stop = LQ_STOP_WATCHPOINT;
        } else if (cpu->singlestep_enabled & SSTEP_ENABLE) {
            answer.result.stop = LQ_STOP_STEP;
        } else if (cpu_breakpoint_test(cpu, answer.result.pc, BP_GDB)) {
            answer.result.stop = LQ_STOP_BREAKPOINT;
        } else {
            answer.has_stop = false;
        }
    } else if (runner->io->mmio_exit) {
        answer.result.stop = LQ_STOP_EXIT;
    } else if (native.exception == EXCP_HLT || native.exception == EXCP_HALTED ||
               (!limit && cpu->halted)) {
        answer.result.stop = LQ_STOP_SLEEP;
    } else {
        answer.result.stop = native.exception == EXCP_INTERRUPT && native.slots == limit
                             ? LQ_STOP_BUDGET : LQ_STOP_EXIT;
    }
    if (answer.has_stop) {
        int requested = qatomic_xchg(&runner->exit_requested, 0);
        if (requested && answer.result.stop != LQ_STOP_FAULT &&
            answer.result.stop != LQ_STOP_BREAKPOINT &&
            answer.result.stop != LQ_STOP_WATCHPOINT &&
            answer.result.stop != LQ_STOP_STEP) {
            answer.result.stop = LQ_STOP_EXIT;
        }
    }
    if (complete) complete(opaque, cpu, &answer.result, answer.has_stop ? 0 : 1);
    bql_unlock();
    *result = answer;
    return answer.has_stop ? 0 : 1;
}
int lq_tcg_arm_run_prepared(LqTcgArmRunner *runner, uint64_t limit,
                           int (*execute)(CPUState *), LqTcgArmRunResult *result)
{
    return run_prepared(runner, limit, execute, NULL, NULL, result);
}

typedef struct LqAtomicScope {
    LqTcgArmRunner *runner;
    int (*execute)(CPUState *);
    uint64_t services;
} LqAtomicScope;
static __thread LqAtomicScope *atomic_scope;

static int execute_resolved(CPUState *cpu)
{
    LqAtomicScope *scope = atomic_scope;
    for (;;) {
        int exception = scope->execute(cpu);
        if (exception != EXCP_ATOMIC) {
            return exception;
        }
        uint64_t remaining = cpu->neg.icount_decr.u16.low + (uint64_t)cpu->icount_extra;
        if (!remaining || qatomic_read(&scope->runner->exit_requested) ||
            qatomic_read(&cpu->exit_request) || scope->runner->io->mmio_exit) {
            return EXCP_INTERRUPT;
        }
        cpu_exec_step_atomic(cpu);
        ++scope->services;
    }
}

int lq_tcg_arm_run_resolved_complete(LqTcgArmRunner *runner, uint64_t limit,
                                    int (*execute)(CPUState *), LqTcgArmCompletion complete,
                                    void *opaque, LqTcgArmRunResult *result)
{
    if (!execute || atomic_scope) {
        return -EINVAL;
    }
    LqAtomicScope scope = {.runner = runner, .execute = execute};
    atomic_scope = &scope;
    int status = run_prepared(runner, limit, execute_resolved, complete, opaque, result);
    atomic_scope = NULL;
    if (status >= 0) {
        result->atomic_services = scope.services;
    }
    return status;
}
int lq_tcg_arm_run_resolved(LqTcgArmRunner *runner, uint64_t limit,
                           int (*execute)(CPUState *), LqTcgArmRunResult *result)
{
    return lq_tcg_arm_run_resolved_complete(runner, limit, execute, NULL, NULL, result);
}
