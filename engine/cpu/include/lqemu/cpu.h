/*
 * LQEMU CPU Engine API, versão 1.
 *
 * A fronteira entre o MCU Engine (tempo, eventos, memória de periférico, periféricos) e quem executa as instruções (o TCG do QEMU
 * para ARM, Xtensa e RISC-V; um interpretador para o AVR). Documento 84, seção 11; documento 85, etapa 2.
 *
 * Regras:
 *  - nenhuma chamada por instrução: run() executa blocos inteiros até gastar o orçamento de ciclos, dormir, ou precisar do MCU Engine;
 *  - o MCU Engine só é chamado nos acessos às regiões de MMIO (map() com host == NULL), e cada chamada leva o ciclo exato do acesso;
 *  - o orçamento é em ciclos do núcleo, não em instruções: o mecanismo soma o custo de cada instrução (ou, se ainda não modela isso,
 *    um ciclo por instrução, e diz isso em cycles_per_instruction_exact = false);
 *  - uma CPU só é usada por uma thread de cada vez; request_exit() é a única função segura de outra thread.
 *
 * Copyright (C) 2026 LasecSimul contributors. SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef LQEMU_CPU_H
#define LQEMU_CPU_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define LQ_CPU_API_VERSION 1u

typedef struct LqCpu LqCpu; /* um núcleo; opaco */

typedef enum LqAccess {
    LQ_ACCESS_READ = 1u,
    LQ_ACCESS_WRITE = 2u,
    LQ_ACCESS_EXEC = 4u,
} LqAccess;

/* Por que run() voltou */
typedef enum LqStop {
    LQ_STOP_BUDGET = 0,  /* gastou o orçamento */
    LQ_STOP_SLEEP,       /* WFI, WFE, waiti: nada a fazer até uma interrupção */
    LQ_STOP_EXIT,        /* request_exit(), ou um acesso de MMIO pediu (LqMmioResult.exit) */
    LQ_STOP_BREAKPOINT,
    LQ_STOP_WATCHPOINT,
    LQ_STOP_STEP,        /* executou o orçamento de uma instrução pedido em modo passo a passo */
    LQ_STOP_FAULT,       /* o núcleo travou (lockup do Cortex-M, exceção dupla): o firmware não tem como seguir */
} LqStop;

typedef enum LqReset {
    LQ_RESET_POWER = 0,  /* tudo, como ao ligar */
    LQ_RESET_SYSTEM,     /* o núcleo e o que ele tem dentro (NVIC no Cortex-M), não a memória */
} LqReset;

/*
 * O que um acesso de MMIO devolve à CPU além do valor.
 *  holds_until: até que ciclo (do mesmo contador de cycles()) o valor lido vale se nada mais acontecer; 0 = não diz. Usado para
 *               pular voltas de espera e para repetir a leitura sem chamar o periférico (documentos 72, 80 e 83).
 *  repeatable:  ler de novo antes de holds_until, sem outro acesso no meio, devolve o mesmo e não muda nada.
 *  exit:        a CPU deve voltar de run() logo depois desta instrução (o acesso mudou algo que o MCU Engine precisa tratar já:
 *               uma interrupção, um evento novo antes do fim do orçamento).
 */
typedef struct LqMmioResult {
    uint64_t holds_until;
    bool repeatable;
    bool exit;
} LqMmioResult;

/* O que o MCU Engine oferece à CPU */
typedef struct LqCpuHost {
    void *opaque;
    /* cycle: índice desde zero, no último ciclo da instrução que faz o acesso */
    uint32_t (*mmio_read)(void *opaque, uint32_t addr, unsigned size, uint64_t cycle, LqMmioResult *result);
    void (*mmio_write)(void *opaque, uint32_t addr, uint32_t value, unsigned size, uint64_t cycle, LqMmioResult *result);
} LqCpuHost;

typedef struct LqRunResult {
    uint64_t cycles;       /* gastos nesta chamada */
    uint64_t instructions; /* executadas nesta chamada */
    LqStop stop;
    uint32_t pc;           /* onde parou */
} LqRunResult;

/* Um mecanismo de execução. Cada implementação exporta uma destas (lq_cpu_engine_tcg_arm, ...). */
typedef struct LqCpuEngine {
    uint32_t api_version;               /* LQ_CPU_API_VERSION com que foi compilado */
    const char *name;                   /* "tcg-arm", "tcg-xtensa", "tcg-riscv", "avr-interp", "test" */
    const char *const *models;          /* os modelos que cria, terminados em NULL: "cortex-m4f", "esp32-lx6", ... */
    bool cycles_per_instruction_exact;  /* false: um ciclo por instrução, como o icount do QEMU de referência */

    LqCpu *(*create)(const char *model, const LqCpuHost *host);
    void (*destroy)(LqCpu *cpu);
    void (*reset)(LqCpu *cpu, LqReset kind);

    /* Uma região do espaço de endereços: host != NULL é memória comum, acessada direto pelo código gerado; host == NULL é MMIO,
     * que chama LqCpuHost. Regiões não se sobrepõem. Devolve 0 ou um código de erro negativo. */
    int (*map)(LqCpu *cpu, uint32_t base, uint32_t size, void *host, unsigned access);

    /* Executa até gastar budget ciclos (o último bloco é encurtado para não passar), dormir, ou ter de voltar. budget = 0 com a CPU
     * dormindo volta na hora com LQ_STOP_SLEEP. */
    LqRunResult (*run)(LqCpu *cpu, uint64_t budget);
    void (*request_exit)(LqCpu *cpu); /* de qualquer thread: run() volta no próximo limite de bloco */

    /* Linhas de interrupção externas ao núcleo (as do NVIC no Cortex-M; as do INTERRUPT no Xtensa; as do controlador no RISC-V) */
    void (*set_irq)(LqCpu *cpu, unsigned line, bool level);

    uint64_t (*cycles)(LqCpu *cpu); /* o contador de ciclos do núcleo, desde o reset de energia */

    /* Depuração e testes: registradores pela numeração do GDB da arquitetura, memória sem efeitos de MMIO */
    uint64_t (*get_reg)(LqCpu *cpu, unsigned reg);
    void (*set_reg)(LqCpu *cpu, unsigned reg, uint64_t value);
    int (*debug_access)(LqCpu *cpu, uint32_t addr, void *buf, size_t n, bool write);
    int (*breakpoint)(LqCpu *cpu, uint32_t addr, bool on);
    int (*watchpoint)(LqCpu *cpu, uint32_t addr, uint32_t size, unsigned access, bool on);
    void (*invalidate)(LqCpu *cpu, uint32_t addr, uint32_t size); /* a memória de código mudou (flash gravada) */

    /* Estado do núcleo, sem a memória: tamanho necessário com buf == NULL */
    size_t (*save)(LqCpu *cpu, void *buf, size_t size);
    int (*load)(LqCpu *cpu, const void *buf, size_t size);
} LqCpuEngine;

/* Os mecanismos que esta compilação tem; NULL se o nome não existe ou a versão da API não confere. */
const LqCpuEngine *lq_cpu_engine(const char *name);

#ifdef __cplusplus
}
#endif

#endif /* LQEMU_CPU_H */
