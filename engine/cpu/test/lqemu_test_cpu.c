/* A CPU de teste (lqemu_test_cpu.h). SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu_test_cpu.h"

#include <stdlib.h>
#include <string.h>

#define TEST_REGIONS 16
#define TEST_LINES 64

struct LqCpu {
    LqCpuHost host;
    LqTestOp *ops;
    size_t count;
    uint32_t pc;         /* índice da operação */
    uint32_t done;       /* instruções já feitas da operação WORK em curso */
    uint32_t reg;        /* registrador 0 */
    uint64_t cycles;
    uint64_t wakeups;
    bool sleeping;
    volatile int exit_requested;
    uint64_t lines;      /* nível de cada linha de interrupção (até 64) */
    struct { uint32_t base, size; void *host; } regions[TEST_REGIONS];
    unsigned regions_used;
};

static const char *const test_models[] = { "test", NULL };

static LqCpu *test_create(const char *model, const LqCpuHost *host)
{
    if (!model || strcmp(model, "test") != 0 || !host) {
        return NULL;
    }
    LqCpu *cpu = calloc(1, sizeof(*cpu));
    if (cpu) {
        cpu->host = *host;
    }
    return cpu;
}

static void test_destroy(LqCpu *cpu)
{
    if (cpu) {
        free(cpu->ops);
        free(cpu);
    }
}

static void test_reset(LqCpu *cpu, LqReset kind)
{
    cpu->pc = cpu->done = cpu->reg = 0;
    cpu->sleeping = false;
    cpu->lines = 0;
    if (kind == LQ_RESET_POWER) {
        cpu->cycles = 0;
        cpu->wakeups = 0;
    }
}

static int test_map(LqCpu *cpu, uint32_t base, uint32_t size, void *host, unsigned access)
{
    (void)access;
    if (cpu->regions_used == TEST_REGIONS || size == 0) {
        return -1;
    }
    for (unsigned i = 0; i < cpu->regions_used; i++) {
        const uint64_t a = cpu->regions[i].base, b = a + cpu->regions[i].size;
        if ((uint64_t)base < b && (uint64_t)base + size > a) {
            return -2;
        }
    }
    cpu->regions[cpu->regions_used].base = base;
    cpu->regions[cpu->regions_used].size = size;
    cpu->regions[cpu->regions_used].host = host;
    cpu->regions_used++;
    return 0;
}

/* Uma operação de MMIO numa região com host == NULL; numa região de memória, acesso direto */
static uint32_t *test_memory(LqCpu *cpu, uint32_t addr, bool *mmio)
{
    for (unsigned i = 0; i < cpu->regions_used; i++) {
        if (addr - cpu->regions[i].base < cpu->regions[i].size) {
            *mmio = cpu->regions[i].host == NULL;
            return *mmio ? NULL : (uint32_t *)((uint8_t *)cpu->regions[i].host + (addr - cpu->regions[i].base));
        }
    }
    *mmio = true; /* fora de qualquer região: o host decide (barramento sem dono) */
    return NULL;
}

static LqRunResult test_run(LqCpu *cpu, uint64_t budget)
{
    LqRunResult r = { 0, 0, LQ_STOP_BUDGET, 0 };

    if (cpu->sleeping && cpu->lines) {
        cpu->sleeping = false;
        cpu->wakeups++;
    }
    while (!cpu->sleeping && cpu->pc < cpu->count) {
        if (cpu->exit_requested) {
            cpu->exit_requested = 0;
            r.stop = LQ_STOP_EXIT;
            break;
        }
        const LqTestOp *op = &cpu->ops[cpu->pc];
        const uint32_t cost = op->cost ? op->cost : 1;
        if (op->kind == LQ_TEST_WORK) {
            const uint64_t left = op->arg - cpu->done, room = budget - r.cycles, take = left < room ? left : room;
            cpu->done += (uint32_t)take;
            r.cycles += take;
            r.instructions += take;
            cpu->cycles += take;
            if (cpu->done < op->arg) {
                break; /* orçamento acabou no meio: o resto fica para a próxima chamada */
            }
            cpu->done = 0;
            cpu->pc++;
            continue;
        }
        if (r.cycles + cost > budget) {
            break; /* a instrução inteira não cabe: não começa */
        }
        LqMmioResult m = { 0, false, false };
        bool mmio;
        uint32_t *mem;
        switch (op->kind) {
        case LQ_TEST_READ:
            mem = test_memory(cpu, op->arg, &mmio);
            /* o acesso acontece no último ciclo da instrução */
            cpu->reg = mmio ? cpu->host.mmio_read(cpu->host.opaque, op->arg, 4, cpu->cycles + cost - 1, &m) : *mem;
            cpu->pc++;
            break;
        case LQ_TEST_WRITE:
            mem = test_memory(cpu, op->arg, &mmio);
            if (mmio) {
                cpu->host.mmio_write(cpu->host.opaque, op->arg, op->value, 4, cpu->cycles + cost - 1, &m);
            } else {
                *mem = op->value;
            }
            cpu->pc++;
            break;
        case LQ_TEST_WFI:
            cpu->pc++;
            if (!cpu->lines) {
                cpu->sleeping = true;
            }
            break;
        case LQ_TEST_JUMP:
            cpu->pc = op->arg;
            break;
        case LQ_TEST_JUMP_IF:
            cpu->pc = (cpu->reg & op->value) ? op->arg : cpu->pc + 1;
            break;
        default:
            cpu->pc++;
            break;
        }
        r.cycles += cost;
        r.instructions++;
        cpu->cycles += cost;
        if (cpu->sleeping) {
            r.stop = LQ_STOP_SLEEP;
            break;
        }
        if (m.exit) {
            r.stop = LQ_STOP_EXIT;
            break;
        }
    }
    if (cpu->sleeping) {
        r.stop = LQ_STOP_SLEEP;
    }
    r.pc = cpu->pc;
    return r;
}

static void test_request_exit(LqCpu *cpu) { cpu->exit_requested = 1; }

static void test_set_irq(LqCpu *cpu, unsigned line, bool level)
{
    if (line < TEST_LINES) {
        cpu->lines = level ? cpu->lines | (UINT64_C(1) << line) : cpu->lines & ~(UINT64_C(1) << line);
    }
}

static uint64_t test_cycles(LqCpu *cpu) { return cpu->cycles; }
static uint64_t test_get_reg(LqCpu *cpu, unsigned reg) { return reg == 0 ? cpu->reg : reg == 15 ? cpu->pc : 0; }
static void test_set_reg(LqCpu *cpu, unsigned reg, uint64_t value)
{
    if (reg == 0) {
        cpu->reg = (uint32_t)value;
    } else if (reg == 15) {
        cpu->pc = (uint32_t)value;
    }
}

static int test_debug_access(LqCpu *cpu, uint32_t addr, void *buf, size_t n, bool write)
{
    for (size_t i = 0; i < n; i++) {
        bool mmio;
        uint32_t *word = test_memory(cpu, (uint32_t)(addr + i) & ~3u, &mmio);
        if (mmio) {
            return -1; /* depuração não toca em periférico */
        }
        uint8_t *byte = (uint8_t *)word + ((addr + i) & 3u);
        if (write) {
            *byte = ((uint8_t *)buf)[i];
        } else {
            ((uint8_t *)buf)[i] = *byte;
        }
    }
    return 0;
}

static int test_unsupported(void) { return -1; }
static int test_breakpoint(LqCpu *cpu, uint32_t addr, bool on) { (void)cpu; (void)addr; (void)on; return test_unsupported(); }
static int test_watchpoint(LqCpu *cpu, uint32_t addr, uint32_t size, unsigned access, bool on)
{
    (void)cpu; (void)addr; (void)size; (void)access; (void)on;
    return test_unsupported();
}
static void test_invalidate(LqCpu *cpu, uint32_t addr, uint32_t size) { (void)cpu; (void)addr; (void)size; }
static size_t test_save(LqCpu *cpu, void *buf, size_t size) { (void)cpu; (void)buf; (void)size; return 0; }
static int test_load(LqCpu *cpu, const void *buf, size_t size) { (void)cpu; (void)buf; (void)size; return -1; }

const LqCpuEngine lq_cpu_engine_test = {
    .api_version = LQ_CPU_API_VERSION,
    .name = "test",
    .models = test_models,
    .cycles_per_instruction_exact = true,
    .create = test_create,
    .destroy = test_destroy,
    .reset = test_reset,
    .map = test_map,
    .run = test_run,
    .request_exit = test_request_exit,
    .set_irq = test_set_irq,
    .cycles = test_cycles,
    .get_reg = test_get_reg,
    .set_reg = test_set_reg,
    .debug_access = test_debug_access,
    .breakpoint = test_breakpoint,
    .watchpoint = test_watchpoint,
    .invalidate = test_invalidate,
    .save = test_save,
    .load = test_load,
};

void lq_test_cpu_program(LqCpu *cpu, const LqTestOp *ops, size_t count)
{
    free(cpu->ops);
    cpu->ops = malloc(count * sizeof(*ops));
    if (cpu->ops) {
        memcpy(cpu->ops, ops, count * sizeof(*ops));
    }
    cpu->count = cpu->ops ? count : 0;
    cpu->pc = cpu->done = 0;
    cpu->sleeping = false;
}

uint64_t lq_test_cpu_wakeups(LqCpu *cpu) { return cpu->wakeups; }
