/*
 * Conformidade da LQEMU CPU Engine API (cpu/include/lqemu/cpu.h), sobre a CPU de teste. Os mesmos casos valem para cada mecanismo
 * novo (TCG, interpretador AVR) quando ele existir: orçamento nunca ultrapassado, ciclo exato do MMIO, instrução inteira ou nada,
 * sono e despertar, pedidos de saída. SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "lqemu/cpu.h"
#include "lqemu/cpu_checked.h"
#include "../cpu/test/lqemu_test_cpu.h"

#include <stdio.h>
#include <stdlib.h>

static int failures;
#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "%s:%d: falhou: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

typedef struct Bus {
    uint64_t last_cycle;
    uint32_t reads, writes, value, written;
    bool exit_on_write;
} Bus;

static uint32_t bus_read(void *opaque, uint32_t addr, unsigned size, uint64_t cycle, LqMmioResult *r)
{
    Bus *b = opaque;
    (void)addr; (void)size; (void)r;
    b->last_cycle = cycle;
    b->reads++;
    return b->value;
}

static void bus_write(void *opaque, uint32_t addr, uint32_t value, unsigned size, uint64_t cycle, LqMmioResult *r)
{
    Bus *b = opaque;
    (void)addr; (void)size;
    b->last_cycle = cycle;
    b->writes++;
    b->written = value;
    r->exit = b->exit_on_write;
}

static LqCpu *make(const LqCpuEngine *e, Bus *bus, const LqTestOp *ops, size_t n)
{
    const LqCpuHost host = { bus, bus_read, bus_write };
    LqCpu *cpu = e->create("test", &host);
    CHECK(cpu != NULL);
    CHECK(e->map(cpu, 0x40000000u, 0x1000u, NULL, LQ_ACCESS_READ | LQ_ACCESS_WRITE) == 0);
    e->reset(cpu, LQ_RESET_POWER);
    lq_test_cpu_program(cpu, ops, n);
    return cpu;
}

int main(void)
{
    const LqCpuEngine *e = lq_cpu_engine("test");
    CHECK(e != NULL);
    CHECK(lq_cpu_engine("nenhum") == NULL);
    CHECK(lq_cpu_engine_checked("tcg-arm",LQ_CPU_CHECKED_API_VERSION) == NULL);
    CHECK(lq_cpu_engine_checked("test",LQ_CPU_API_VERSION) == NULL);
#ifdef LQEMU_WITH_AVR_CHECKED_EXPERIMENT
    CHECK(lq_cpu_engine_checked("avr-experimental",LQ_CPU_CHECKED_API_VERSION) != NULL);
#else
    CHECK(lq_cpu_engine_checked("avr-experimental",LQ_CPU_CHECKED_API_VERSION) == NULL);
#endif
    if (!e) {
        return 1;
    }

    { /* o orçamento nunca passa, e o trabalho continua de onde parou */
        Bus bus = { 0 };
        const LqTestOp ops[] = { { LQ_TEST_WORK, 1000, 0, 0 }, { LQ_TEST_JUMP, 0, 0, 0 } };
        LqCpu *cpu = make(e, &bus, ops, 2);
        LqRunResult r = e->run(cpu, 300);
        CHECK(r.cycles == 300 && r.stop == LQ_STOP_BUDGET);
        r = e->run(cpu, 1000);
        CHECK(r.cycles == 1000 && r.stop == LQ_STOP_BUDGET);
        CHECK(e->cycles(cpu) == 1300);
        e->destroy(cpu);
    }
    { /* o acesso de MMIO leva o ciclo exato em que acontece: o último ciclo da instrução */
        Bus bus = { .value = 7 };
        const LqTestOp ops[] = { { LQ_TEST_WORK, 10, 0, 0 }, { LQ_TEST_READ, 0x40000008u, 0, 3 }, { LQ_TEST_WORK, 5, 0, 0 } };
        LqCpu *cpu = make(e, &bus, ops, 3);
        LqRunResult r = e->run(cpu, 100);
        CHECK(bus.reads == 1 && bus.last_cycle == 12);
        CHECK(e->get_reg(cpu, 0) == 7);
        CHECK(r.cycles == 18);
        e->destroy(cpu);
    }
    { /* uma instrução que não cabe no orçamento não começa (e o acesso não acontece) */
        Bus bus = { 0 };
        const LqTestOp ops[] = { { LQ_TEST_WORK, 9, 0, 0 }, { LQ_TEST_READ, 0x40000000u, 0, 3 } };
        LqCpu *cpu = make(e, &bus, ops, 2);
        LqRunResult r = e->run(cpu, 10);
        CHECK(r.cycles == 9 && bus.reads == 0 && r.stop == LQ_STOP_BUDGET);
        r = e->run(cpu, 10);
        CHECK(r.cycles == 3 && bus.reads == 1 && bus.last_cycle == 11);
        e->destroy(cpu);
    }
    { /* um acesso que pede saída volta logo depois da instrução */
        Bus bus = { .exit_on_write = true };
        const LqTestOp ops[] = { { LQ_TEST_WRITE, 0x40000004u, 0x55, 1 }, { LQ_TEST_WORK, 100, 0, 0 } };
        LqCpu *cpu = make(e, &bus, ops, 2);
        LqRunResult r = e->run(cpu, 1000);
        CHECK(r.stop == LQ_STOP_EXIT && r.cycles == 1 && bus.written == 0x55);
        e->destroy(cpu);
    }
    { /* WFI dorme; sem interrupção continua dormindo sem gastar nada; a linha levantada acorda */
        Bus bus = { 0 };
        const LqTestOp ops[] = { { LQ_TEST_WORK, 4, 0, 0 }, { LQ_TEST_WFI, 0, 0, 0 }, { LQ_TEST_WORK, 6, 0, 0 },
                                 { LQ_TEST_JUMP, 1, 0, 0 } };
        LqCpu *cpu = make(e, &bus, ops, 4);
        LqRunResult r = e->run(cpu, 1000);
        CHECK(r.stop == LQ_STOP_SLEEP && r.cycles == 5);
        r = e->run(cpu, 1000);
        CHECK(r.stop == LQ_STOP_SLEEP && r.cycles == 0);
        e->set_irq(cpu, 3, true);
        e->set_irq(cpu, 3, false);
        r = e->run(cpu, 1000); /* a linha baixou antes de a CPU rodar: o WFI não acorda (nível, não borda) */
        CHECK(r.stop == LQ_STOP_SLEEP && r.cycles == 0);
        e->set_irq(cpu, 3, true);
        r = e->run(cpu, 7);
        CHECK(lq_test_cpu_wakeups(cpu) == 1 && r.cycles == 7);
        e->destroy(cpu);
    }
    { /* pedido de saída de fora */
        Bus bus = { 0 };
        const LqTestOp ops[] = { { LQ_TEST_WORK, 10, 0, 0 }, { LQ_TEST_JUMP, 0, 0, 0 } };
        LqCpu *cpu = make(e, &bus, ops, 2);
        e->request_exit(cpu);
        LqRunResult r = e->run(cpu, 1000);
        CHECK(r.stop == LQ_STOP_EXIT && r.cycles == 0);
        e->destroy(cpu);
    }
    { /* uma espera por flag: lê até o bit 0 aparecer */
        Bus bus = { .value = 0 };
        const LqTestOp ops[] = { { LQ_TEST_READ, 0x40000010u, 0, 2 }, { LQ_TEST_JUMP_IF, 3, 1, 0 }, { LQ_TEST_JUMP, 0, 0, 0 },
                                 { LQ_TEST_WFI, 0, 0, 0 } };
        LqCpu *cpu = make(e, &bus, ops, 4);
        LqRunResult r = e->run(cpu, 40); /* 4 ciclos por volta: 10 voltas */
        CHECK(bus.reads == 10 && r.cycles == 40);
        bus.value = 1;
        r = e->run(cpu, 40);
        CHECK(r.stop == LQ_STOP_SLEEP && r.cycles == 4);
        e->destroy(cpu);
    }

    if (failures) {
        fprintf(stderr, "%d falha(s)\n", failures);
        return 1;
    }
    printf("cpu_api_test: ok\n");
    return 0;
}
