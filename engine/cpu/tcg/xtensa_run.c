/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "target/xtensa/cpu.h"
#include "exec/breakpoint.h"
#include "qemu/main-loop.h"
#include "hw/irq.h"
#include "xtensa_run.h"

static bool owner(CPUState *cpu)
{
    return cpu && current_cpu == cpu && qemu_cpu_is_self(cpu);
}

int lq_tcg_xtensa_runner_init(LqTcgXtensaRunner *runner, LqTcgHostIo *io)
{
    if (!runner || !io || !owner(io->cpu) || !bql_locked() ||
        qatomic_read(&io->cpu->running) || io->active) return -EINVAL;
    if (!object_dynamic_cast(OBJECT(io->cpu), TYPE_XTENSA_CPU)) return -ENOTSUP;
    const XtensaConfig *config = XTENSA_CPU(io->cpu)->env.config;
    if (!config || (strcmp(config->name, "esp32") &&
                    strcmp(config->name, "esp32s3"))) return -ENOTSUP;
    *runner = (LqTcgXtensaRunner) {.io = io};
    bool ready = lq_tcg_exit_gate_init(&runner->exit_gate, io->cpu,
                                      &runner->exit_requested);
    g_assert(ready);
    return 0;
}

bool lq_tcg_xtensa_runner_request_exit(LqTcgXtensaRunner *runner)
{
    return runner && lq_tcg_exit_gate_request(&runner->exit_gate);
}
int lq_tcg_xtensa_runner_set_irq(LqTcgXtensaRunner *runner,unsigned line,bool level)
{
    if(!runner || !runner->io || !owner(runner->io->cpu) || !bql_locked() ||
       runner->io->active || qatomic_read(&runner->io->cpu->running))return -EINVAL;
    CPUXtensaState *env=&XTENSA_CPU(runner->io->cpu)->env;
    if(line>=env->config->nextint || !env->ext_irq_inputs[line])return -EINVAL;
    qemu_set_irq(env->ext_irq_inputs[line],level);return 0;
}

int lq_tcg_xtensa_run_prepared(LqTcgXtensaRunner *runner, uint64_t limit,
                             int (*execute)(CPUState *), LqTcgXtensaRunResult *out)
{
    if (!runner || !runner->io || !execute || !out ||
        !owner(runner->io->cpu) || bql_locked()) return -EINVAL;
    LqTcgPreparedResult native;
    if (!lq_tcg_host_run_prepared(runner->io, limit, execute, &native)) return -EINVAL;
    CPUState *cpu = runner->io->cpu;
    bql_lock();
    LqTcgXtensaRunResult answer = {
        .native = native,
        .result = {.cycles = native.slots, .instructions = native.instructions,
                   .pc = XTENSA_CPU(cpu)->env.pc},
        .has_stop = true,
    };
    if (native.exception == EXCP_DEBUG) {
        if (cpu->watchpoint_hit) answer.result.stop = LQ_STOP_WATCHPOINT;
        else if (cpu->singlestep_enabled & SSTEP_ENABLE) answer.result.stop = LQ_STOP_STEP;
        else if (cpu_breakpoint_test(cpu, answer.result.pc, BP_GDB))
            answer.result.stop = LQ_STOP_BREAKPOINT;
        else answer.has_stop = false;
    } else if (native.exception != EXCP_INTERRUPT && native.exception != EXCP_HLT &&
               native.exception != EXCP_HALTED && native.exception != EXCP_YIELD) {
        answer.has_stop = false;
    } else if (runner->io->mmio_exit) answer.result.stop = LQ_STOP_EXIT;
    else if (native.exception == EXCP_HLT || native.exception == EXCP_HALTED ||
             (!limit && cpu->halted)) answer.result.stop = LQ_STOP_SLEEP;
    else answer.result.stop = native.exception == EXCP_INTERRUPT && native.slots == limit
                            ? LQ_STOP_BUDGET : LQ_STOP_EXIT;
    if (answer.has_stop && qatomic_xchg(&runner->exit_requested, 0) &&
        answer.result.stop != LQ_STOP_BREAKPOINT && answer.result.stop != LQ_STOP_WATCHPOINT &&
        answer.result.stop != LQ_STOP_STEP) answer.result.stop = LQ_STOP_EXIT;
    bql_unlock();
    *out = answer;
    return answer.has_stop ? 0 : 1;
}
