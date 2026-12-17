/*
 * Um mecanismo de execução de teste para a LQEMU CPU Engine API: em vez de instruções de uma arquitetura, uma lista de operações
 * com custo em ciclos. Serve para testar a API e o MCU Engine (tempo, eventos, MMIO) sem o QEMU.
 * Copyright (C) 2026 LasecSimul contributors. SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef LQEMU_TEST_CPU_H
#define LQEMU_TEST_CPU_H

#include "lqemu/cpu.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum LqTestOpKind {
    LQ_TEST_WORK = 0, /* arg instruções de um ciclo cada (pode parar no meio, como um bloco encurtado) */
    LQ_TEST_READ,     /* lê arg (4 bytes) do MMIO para o registrador 0; custa `cost` ciclos (0 = 1) */
    LQ_TEST_WRITE,    /* escreve value em arg; custa `cost` ciclos */
    LQ_TEST_WFI,      /* dorme até uma linha de interrupção levantada */
    LQ_TEST_JUMP,     /* vai para a operação arg; custa 1 ciclo */
    LQ_TEST_JUMP_IF,  /* vai para arg se (registrador 0 & value) != 0; custa 1 ciclo */
} LqTestOpKind;

typedef struct LqTestOp {
    LqTestOpKind kind;
    uint32_t arg;
    uint32_t value;
    uint32_t cost;
} LqTestOp;

extern const LqCpuEngine lq_cpu_engine_test;

/* O programa que a CPU de teste executa (copiado); o PC volta a 0 */
void lq_test_cpu_program(LqCpu *cpu, const LqTestOp *ops, size_t count);
/* Quantas vezes uma linha de interrupção acordou a CPU do WFI */
uint64_t lq_test_cpu_wakeups(LqCpu *cpu);

#ifdef __cplusplus
}
#endif

#endif
