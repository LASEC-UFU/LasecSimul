/* O nucleo Cortex-M4 como um sistema operacional e um programa com defeito o usam: falhas, acesso desalinhado, MPU, FPU na
 * interrupcao, troca de tarefas. Varios destes casos ja' foram defeito do QEMU; o numero da issue vai no comentario, e a
 * lista inteira esta' em docs/stm32-qemu-issues-audit.md. */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "selftest.h"

#define SCB_CCR REG(0xE000ED14u)
#define SCB_SHPR(exception) (*(volatile uint8_t *)(0xE000ED14u + (exception)))
#define SCB_SHCSR REG(0xE000ED24u)
#define SCB_CFSR REG(0xE000ED28u)
#define SCB_HFSR REG(0xE000ED2Cu)
#define SCB_DFSR REG(0xE000ED30u)
#define SCB_MMFAR REG(0xE000ED34u)
#define SCB_BFAR REG(0xE000ED38u)
#define SCB_ICSR REG(0xE000ED04u)
#define NVIC_STIR REG(0xE000EF00u)
#define TIM7(offset) REG(0x40001400u + (offset)) /* CR1 0, DIER 0xC, SR 0x10, EGR 0x14, PSC 0x28, ARR 0x2C */
#define MPU_TYPE REG(0xE000ED90u)
#define MPU_CTRL REG(0xE000ED94u)
#define MPU_RNR REG(0xE000ED98u)
#define MPU_RBAR REG(0xE000ED9Cu)
#define MPU_RASR REG(0xE000EDA0u)

enum { HARDFAULT = 3, MEMMANAGE, BUSFAULT, USAGEFAULT, SVCALL = 11, DEBUGMON, PENDSV = 14 };
#define CFSR_IACCVIOL (1u << 0)
#define CFSR_DACCVIOL (1u << 1)
#define CFSR_MMARVALID (1u << 7)
#define CFSR_PRECISERR (1u << 9)
#define CFSR_BFARVALID (1u << 15)
#define CFSR_UNDEFINSTR (1u << 16)
#define CFSR_INVSTATE (1u << 17)
#define CFSR_UNALIGNED (1u << 24)
#define CFSR_DIVBYZERO (1u << 25)
#define HFSR_FORCED (1u << 30)
#define HFSR_DEBUGEVT (1u << 31)

#define PAST_SRAM 0x20020000u /* o primeiro endereco depois dos 128 KB: o barramento responde com erro */

/* ------------------------------------------------------------------ rodar um trecho que pode falhar, e voltar dele */

static volatile struct { uint32_t exception, cfsr, hfsr, dfsr, mmfar, bfar, r0, r1, pc; } fault;
uint32_t attempt_sp;
extern char attempt_back[];

/* Chama `code(argument)` e volta, mesmo que ela caia numa falha. */
__attribute__((naked, noinline)) static void attempt(void (*code)(uint32_t), uint32_t argument)
{
    (void)code;
    (void)argument;
    __asm__ volatile("push {r4-r11, lr}\n ldr r2, =attempt_sp\n str sp, [r2]\n mov r2, r0\n mov r0, r1\n blx r2\n"
                     ".global attempt_back\n attempt_back:\n ldr r2, =attempt_sp\n ldr sp, [r2]\n pop {r4-r11, pc}\n .ltorg");
}
__attribute__((used)) static void fault_taken(uint32_t *frame)
{
    uint32_t number;
    __asm__ volatile("mrs %0, ipsr" : "=r"(number));
    fault.exception = number;
    fault.cfsr = SCB_CFSR;
    fault.hfsr = SCB_HFSR;
    fault.dfsr = SCB_DFSR;
    fault.mmfar = SCB_MMFAR;
    fault.bfar = SCB_BFAR;
    fault.r0 = frame[0];
    fault.r1 = frame[1];
    fault.pc = frame[6];
    SCB_CFSR = fault.cfsr;
    SCB_HFSR = fault.hfsr;
    SCB_DFSR = fault.dfsr;
    frame[6] = (uint32_t)attempt_back & ~1u;
    frame[7] = (frame[7] & ~0x0600FC00u) | (1u << 24); /* fora de um bloco IT, em Thumb */
    __asm__ volatile("msr control, %0\n isb" : : "r"(0u)); /* quem falhou sem privilegio volta com ele, e na pilha principal */
}
__attribute__((naked)) static void fault_entry(void)
{
    __asm__ volatile("tst lr, #4\n ite eq\n mrseq r0, msp\n mrsne r0, psp\n b fault_taken");
}
/* A falha que `code` causou (0: nenhuma), com os registradores dela em `fault`. */
static uint32_t fault_of(void (*code)(uint32_t), uint32_t argument)
{
    fault.exception = 0;
    attempt(code, argument);
    return fault.exception;
}

static void undefined(uint32_t unused) { (void)unused; __asm__ volatile("udf #0"); }
static void jump(uint32_t address) { __asm__ volatile("bx %0" : : "r"(address) : "lr"); }
static void breakpoint(uint32_t unused) { (void)unused; __asm__ volatile("bkpt #1"); }
static volatile uint32_t loaded;
static void load(uint32_t address) { loaded = REG(address); }
static void store(uint32_t address) { REG(address) = 0x12345678u; }
static void divide(uint32_t by) { __asm__ volatile("udiv %0, %1, %2" : "=r"(loaded) : "r"(100u), "r"(by)); }
static void unprivileged_load(uint32_t address)
{
    __asm__ volatile("msr control, %0\n isb" : : "r"(5u));
    loaded = REG(address);
}

static void fault_tests(void)
{
    for (int exception = HARDFAULT; exception <= USAGEFAULT; exception++) exception_on(exception, fault_entry);
    exception_on(DEBUGMON, fault_entry);

    /* cada falha no tratador dela. O desvio para 0xdeadbeef (issue 1740) caia numa assercao do QEMU. */
    SCB_SHCSR |= 7u << 16;
    const bool undef = fault_of(undefined, 0) == USAGEFAULT && fault.cfsr == CFSR_UNDEFINSTR;
    const bool wild = fault_of(jump, 0xDEADBEEFu) == MEMMANAGE && fault.cfsr == CFSR_IACCVIOL && fault.pc == 0xDEADBEEEu;
    const bool state = fault_of(jump, 0x08000100u) == USAGEFAULT && fault.cfsr == CFSR_INVSTATE;
    const bool bus = fault_of(load, PAST_SRAM) == BUSFAULT && fault.cfsr == (CFSR_PRECISERR | CFSR_BFARVALID) && fault.bfar == PAST_SRAM;
    SCB_CCR |= 1u << 4;
    const bool by_zero = fault_of(divide, 0) == USAGEFAULT && fault.cfsr == CFSR_DIVBYZERO;
    SCB_CCR &= ~(1u << 4);
    loaded = 1;
    const bool zero = fault_of(divide, 0) == 0 && loaded == 0;
    const bool user = fault_of(unprivileged_load, 0xE000ED08u) == BUSFAULT;
    report("falhas", undef && wild && state && bus && by_zero && zero && user,
           "indefinida=%d endereco=%d estado=%d barramento=%d divisao=%d sem_trap=%d sem_privilegio=%d", undef, wild, state, bus, by_zero,
           zero, user);

    /* sem o tratador ligado tudo sobe para o HardFault. O BKPT sem depurador (issue 1775) tambem, com o bit dele. */
    SCB_SHCSR &= ~(7u << 16);
    const bool forced = fault_of(undefined, 0) == HARDFAULT && fault.hfsr == HFSR_FORCED && fault.cfsr == CFSR_UNDEFINSTR;
    const bool bkpt = fault_of(breakpoint, 0) == HARDFAULT && fault.hfsr == HFSR_DEBUGEVT && (fault.dfsr & 2u);
    DEMCR |= 1u << 16;
    const bool monitor = fault_of(breakpoint, 0) == DEBUGMON;
    DEMCR &= ~(1u << 16);
    report("hardfault", forced && bkpt && monitor, "forcado=%d bkpt=%d (HFSR=%08lx DFSR=%lx) monitor=%d", forced, bkpt, fault.hfsr,
           fault.dfsr, monitor);

    /* BFHFNMIGN com FAULTMASK: o programa pergunta se ha' algo no endereco, sem excecao nenhuma */
    SCB_CCR |= 1u << 8;
    fault.exception = 0;
    __asm__ volatile("cpsid f");
    load(PAST_SRAM);
    const uint32_t seen = SCB_CFSR;
    __asm__ volatile("cpsie f");
    SCB_CCR &= ~(1u << 8);
    SCB_CFSR = seen;
    report("sonda_de_endereco", fault.exception == 0 && seen == (CFSR_PRECISERR | CFSR_BFARVALID), "excecao=%lu CFSR=%08lx",
           fault.exception, seen);
}

/* ------------------------------------------------------------------ acessos desalinhados (issues 1154, 2326 e 2542) */

static uint8_t bytes[64] __attribute__((aligned(64)));

static void load_double(uint32_t address) { __asm__ volatile("ldrd r2, r3, [%0]" : : "r"(address) : "r2", "r3"); }
static void store_double(uint32_t address) { __asm__ volatile("strd r2, r3, [%0]" : : "r"(address) : "memory"); }
static void load_many(uint32_t address) { __asm__ volatile("ldmia %0, {r2, r3}" : : "r"(address) : "r2", "r3"); }
static void load_exclusive(uint32_t address) { __asm__ volatile("ldrex r2, [%0]" : : "r"(address) : "r2"); }
static void load_float(uint32_t address) { __asm__ volatile("vldr s0, [%0]" : : "r"(address) : "s0"); }

static void unaligned_tests(void)
{
    for (unsigned i = 0; i < sizeof bytes; i++) bytes[i] = (uint8_t)(i + 1);
    uint32_t pointer = (uint32_t)bytes + 1, word, half;
    __asm__ volatile("ldr %0, [%2], #4\n ldrh %1, [%2], #2" : "=&r"(word), "=&r"(half), "+r"(pointer));
    const bool loads = word == 0x05040302u && half == 0x0706u && pointer == (uint32_t)bytes + 7;
    __asm__ volatile("str %1, [%0, #4]!" : "+r"(pointer) : "r"(0xA1B2C3D4u) : "memory");
    const bool stores = bytes[11] == 0xD4 && bytes[14] == 0xA1 && bytes[10] == 11 && bytes[15] == 16;

    SCB_SHCSR |= 7u << 16;
    static void (*const aligned_only[])(uint32_t) = {load_double, store_double, load_many, load_exclusive, load_float};
    uint32_t refused = 0;
    for (unsigned i = 0; i < 5; i++) refused |= (fault_of(aligned_only[i], (uint32_t)bytes + 2) == USAGEFAULT && fault.cfsr == CFSR_UNALIGNED) << i;
    SCB_CCR |= 1u << 3;
    const bool trap = fault_of(load, (uint32_t)bytes + 1) == USAGEFAULT && fault.cfsr == CFSR_UNALIGNED && fault_of(load, (uint32_t)bytes) == 0;
    SCB_CCR &= ~(1u << 3);
    report("acesso_desalinhado", loads && stores && refused == 0x1F && trap, "le=%d grava=%d recusa=%02lx trap=%d", loads, stores, refused, trap);
}

/* ------------------------------------------------------------------ instrucoes */

static void instruction_tests(void)
{
    /* ISB dentro de um bloco IT (issue 2942), e um LDM de um registrador so' (1799) */
    uint32_t in_it = 0, popped = 0;
    __asm__ volatile("cmp %0, #0\n ittt eq\n isbeq sy\n addeq %0, #1\n isbeq sy" : "+r"(in_it) : : "cc");
    __asm__ volatile("mov r0, #77\n push {r0}\n mov r0, #0\n .inst.w 0xe8bd0001\n mov %0, r0" : "=r"(popped) : : "r0");
    /* uma interrupcao entre o LDREX e o STREX faz o STREX falhar */
    static volatile uint32_t shared;
    uint32_t kept, lost;
    __asm__ volatile("ldrex r2, [%1]\n strex %0, r2, [%1]" : "=&r"(kept) : "r"(&shared) : "r2", "memory");
    __asm__ volatile("ldrex r2, [%1]\n svc #0\n strex %0, r2, [%1]" : "=&r"(lost) : "r"(&shared) : "r2", "memory");
    report("instrucoes", in_it == 1 && popped == 77 && kept == 0 && lost == 1, "isb_no_it=%lu ldm_de_um=%lu strex=%lu strex_depois_de_excecao=%lu",
           in_it, popped, kept, lost);
}

/* ------------------------------------------------------------------ MPU */

static void execute(uint32_t address) { ((void (*)(void))(address | 1u))(); }

static void mpu_region(uint32_t number, uint32_t base, uint32_t attributes)
{
    MPU_RNR = number;
    MPU_RBAR = base;
    MPU_RASR = attributes;
}
static void mpu_tests(void)
{
    /* o Cortex-M4 do F405 tem 8 regioes (a issue 1772 era uma placa com o numero errado) */
    const uint32_t type = MPU_TYPE;
    /* 32 bytes, menos do que a pagina do QEMU: o vizinho continua livre, e um LDRD que termina na regiao falha */
    static uint32_t zone[32] __attribute__((aligned(64)));
    const uint32_t base = (uint32_t)zone;
    memset(zone, 0, sizeof zone);
    zone[16] = 0x47704770u; /* bx lr */
    SCB_SHCSR |= 7u << 16;
    mpu_region(0, base + 32, 1u | (4u << 1));                                /* sem acesso */
    mpu_region(1, base + 64, 1u | (4u << 1) | (6u << 24) | (1u << 28));      /* so' leitura, sem execucao */
    MPU_CTRL = 5u;
    __asm__ volatile("dsb\n isb");
    const bool closed = fault_of(load, base + 32) == MEMMANAGE && fault.cfsr == (CFSR_DACCVIOL | CFSR_MMARVALID) && fault.mmfar == base + 32;
    const bool next = fault_of(load, base + 28) == 0 && fault_of(store, base + 28) == 0 && fault_of(load, base + 64) == 0;
    const bool read_only = fault_of(store, base + 64) == MEMMANAGE && fault.mmfar == base + 64;
    const bool no_run = fault_of(execute, base + 64) == MEMMANAGE && fault.cfsr == CFSR_IACCVIOL;
    /* o LDRD que falha na segunda palavra deixa a base como estava */
    uint32_t pointer = base + 28;
    fault.exception = 0;
    attempt(load_double, pointer);
    const bool double_word = fault.exception == MEMMANAGE && fault.mmfar == base + 32;
    MPU_CTRL = 0;
    __asm__ volatile("dsb\n isb");
    const bool runs = fault_of(execute, base + 64) == 0;
    mpu_region(0, 0, 0);
    mpu_region(1, 0, 0);
    SCB_SHCSR &= ~(7u << 16);
    report("mpu", type == 0x800u && closed && next && read_only && no_run && double_word && runs,
           "TYPE=%03lx fechada=%d vizinho=%d so_leitura=%d sem_execucao=%d ldrd=%d desligada=%d", type, closed, next, read_only, no_run,
           double_word, runs);
}

/* ------------------------------------------------------------------ FPU */

static float fma_of(uint32_t a, uint32_t b, uint32_t c)
{
    float x, y, z;
    memcpy(&x, &a, 4);
    memcpy(&y, &b, 4);
    memcpy(&z, &c, 4);
    __asm__ volatile("vfma.f32 %0, %1, %2" : "+t"(z) : "t"(x), "t"(y));
    return z;
}
static uint32_t bits_of(float value)
{
    uint32_t bits;
    memcpy(&bits, &value, 4);
    return bits;
}
static int32_t rounded(float value, uint32_t mode)
{
    uint32_t fpscr;
    float out;
    __asm__ volatile("vmrs %0, fpscr" : "=r"(fpscr));
    __asm__ volatile("vmsr fpscr, %0" : : "r"((fpscr & ~(3u << 22)) | (mode << 22)));
    __asm__ volatile("vcvtr.s32.f32 %0, %1" : "=t"(out) : "t"(value));
    __asm__ volatile("vmsr fpscr, %0" : : "r"(fpscr));
    return (int32_t)bits_of(out);
}

static volatile uint32_t fpu_interrupts;
static void fpu_handler(void)
{
    __asm__ volatile("vmov.f32 s0, #1.0\n vmov.f32 s1, s0\n vadd.f32 s15, s0, s1\n vmov.f32 s16, s16" : : : "s0", "s1", "s15");
    fpu_interrupts++;
}

static void fpu_core_tests(void)
{
    /* com o "inexato" ja' marcado o QEMU passa a usar a FMA do computador (issue 5023) */
    volatile float third = 1.0f / 3.0f, inexact = third * 1.1f;
    (void)inexact;
    const uint32_t once = bits_of(fma_of(0x3F800001u, 0x3F7FFFFEu, 0x4B800001u));
    const uint32_t wide = bits_of(fma_of(0x7F7FFFFFu, 0x40000000u, 0xFF7FFFFFu));
    /* ao par mais proximo, para cima, para baixo, para zero (issue 1788) */
    const bool modes = rounded(-8.5f, 0) == -8 && rounded(3.5f, 0) == 4 && rounded(2.1f, 1) == 3 && rounded(-2.1f, 2) == -3 && rounded(-2.9f, 3) == -2;
    report("fpu_arredondamento", once == 0x4B800001u && wide == 0x7F7FFFFFu && modes, "fma=%08lx e %08lx modos=%d", once, wide, modes);

    /* os 32 registradores e o FPSCR passam por uma interrupcao que usa a FPU */
    static uint32_t before[33], after[33];
    for (unsigned i = 0; i < 32; i++) before[i] = 0x40000000u + i * 0x01010101u;
    irq_on(80, fpu_handler);
    fpu_interrupts = 0;
    __asm__ volatile("vldmia %0, {s0-s31}\n str %2, [%3]\n dsb\n isb\n vstmia %1, {s0-s31}" : :
                     "r"(before), "r"(after), "r"(80u), "r"(&NVIC_STIR) : "memory", "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "s8",
                     "s9", "s10", "s11", "s12", "s13", "s14", "s15", "s16", "s17", "s18", "s19", "s20", "s21", "s22", "s23", "s24", "s25",
                     "s26", "s27", "s28", "s29", "s30", "s31");
    irq_off(80);
    report("fpu_na_interrupcao", fpu_interrupts == 1 && !memcmp(before, after, 32 * 4), "interrupcoes=%lu registradores=%s", fpu_interrupts,
           memcmp(before, after, 32 * 4) ? "mudaram" : "iguais");
}

/* ------------------------------------------------------------------ duas tarefas, como um sistema operacional as troca */

static uint32_t stacks[2][128] __attribute__((aligned(8)));
uint32_t *task_stack[2];
volatile uint32_t task_now, task_switches;
static volatile float totals[2];
#define SWITCHES 400u

static void task(uint32_t which)
{
    float total = 0;
    for (uint32_t turn = 1; task_switches < SWITCHES; turn++) {
        total += which ? 0.5f : 2.0f; /* fica num registrador da FPU, por cima da troca */
        totals[which] = total;
        if (turn % 4u == 0) SCB_ICSR = 1u << 28; /* pede o PendSV */
    }
    __asm__ volatile("svc #1");
    for (;;) {}
}
/* O PendSV guarda r4-r11, s16-s31 e o LR na pilha da tarefa, como o FreeRTOS. */
__attribute__((naked)) static void switch_task(void)
{
    __asm__ volatile("mrs r0, psp\n tst lr, #16\n it eq\n vstmdbeq r0!, {s16-s31}\n stmdb r0!, {r4-r11, lr}\n"
                     "ldr r1, =task_now\n ldr r2, [r1]\n ldr r3, =task_stack\n str r0, [r3, r2, lsl #2]\n eor r2, r2, #1\n str r2, [r1]\n"
                     "ldr r1, =task_switches\n ldr r0, [r1]\n adds r0, #1\n str r0, [r1]\n"
                     "ldr r0, [r3, r2, lsl #2]\n ldmia r0!, {r4-r11, lr}\n tst lr, #16\n it eq\n vldmiaeq r0!, {s16-s31}\n msr psp, r0\n bx lr\n .ltorg");
}
/* svc #0: nada. svc #2, do programa principal: guarda o contexto dele e comeca a tarefa 0. svc #1, de uma tarefa: volta a ele. */
__attribute__((naked)) static void service(void)
{
    __asm__ volatile("tst lr, #4\n ite eq\n mrseq r0, msp\n mrsne r0, psp\n ldr r1, [r0, #24]\n ldrb r1, [r1, #-2]\n"
                     "cmp r1, #2\n beq 2f\n cmp r1, #1\n beq 1f\n bx lr\n"
                     "2: push {r4-r11, lr}\n vpush {s16-s31}\n ldr r3, =task_stack\n ldr r0, [r3]\n ldmia r0!, {r4-r11, lr}\n msr psp, r0\n bx lr\n"
                     "1: vpop {s16-s31}\n pop {r4-r11, lr}\n bx lr\n .ltorg");
}
static void task_tests(void)
{
    for (uint32_t which = 0; which < 2; which++) {
        uint32_t *top = stacks[which] + 128;
        *--top = 1u << 24;        /* xPSR: Thumb */
        *--top = (uint32_t)task & ~1u;
        top -= 6;                 /* LR, r12, r3 a r0 */
        top[0] = which;
        *--top = 0xFFFFFFFDu;     /* volta para a tarefa, na pilha dela, sem contexto de FPU */
        top -= 8;
        task_stack[which] = top;
    }
    task_now = task_switches = 0;
    exception_on(PENDSV, switch_task);
    SCB_SHPR(PENDSV) = 0xFFu;
    const uint32_t from = cycles_now();
    __asm__ volatile("svc #2" : : : "memory");
    const uint32_t us = (cycles_now() - from) / (hclk / 1000000u);
    report("troca_de_tarefas", task_switches >= SWITCHES && totals[0] == 4.0f * totals[1] && totals[1] > 0, "%lu trocas em %lu us, %ld e %ld voltas",
           task_switches, us, (long)(totals[0] / 2.0f), (long)(totals[1] * 2.0f));
}

/* ------------------------------------------------------------------ prioridades e o sono na saida */

static volatile uint32_t order;
static void high_handler(void) { order = order * 10u + 2u; }
static void low_handler(void)
{
    order = order * 10u + 1u;
    NVIC_STIR = 79;                        /* mais urgente: entra ja', no meio desta */
    __asm__ volatile("dsb\n isb");
    order = order * 10u + 3u;
    NVIC_STIR = 78;                        /* menos urgente: so' depois */
    __asm__ volatile("dsb\n isb");
    order = order * 10u + 4u;
}
static void last_handler(void) { order = order * 10u + 5u; }

static volatile uint32_t exits;
static void exit_handler(void)
{
    if (++exits == 3) SCB_SCR &= ~2u;
    TIM7(0x10) = 0;
}

static void nesting_tests(void)
{
    irq_on(79, high_handler);
    irq_on(80, low_handler);
    irq_on(78, last_handler);
    NVIC_IPR(79) = 0x10u;
    NVIC_IPR(80) = 0x20u;
    NVIC_IPR(78) = 0x30u;
    order = 0;
    NVIC_STIR = 80;
    __asm__ volatile("dsb\n isb");
    for (int irq = 78; irq <= 80; irq++) {
        irq_off(irq);
        NVIC_IPR(irq) = 0;
    }
    report("interrupcoes_aninhadas", order == 12345u, "ordem=%lu (certa 12345)", order);

    /* SLEEPONEXIT: o programa principal so' anda depois que um tratador o desliga */
    RCC_APB1ENR |= 1u << 5;
    TIM7(0x28) = 2u * pclk1 / 1000000u - 1u;
    TIM7(0x2C) = 99; /* 100 us */
    TIM7(0x14) = 1;
    TIM7(0x10) = 0;
    TIM7(0x0C) = 1;
    exits = 0;
    irq_on(55, exit_handler);
    SYST_CSR = 5u; /* sem a interrupcao do SysTick: ela tambem acordaria e dormiria, mas sem contar */
    SCB_SCR |= 2u;
    TIM7(0) = 1;
    __asm__ volatile("dsb\n wfi");
    const uint32_t woke = exits;
    TIM7(0) = 0;
    SYST_CSR = 7u;
    irq_off(55);
    report("sono_na_saida", woke == 3, "%lu interrupcoes antes de o programa andar (certo 3)", woke);
}

void core_tests(void)
{
    exception_on(SVCALL, service);
    fault_tests();
    unaligned_tests();
    instruction_tests();
    mpu_tests();
    fpu_core_tests();
    task_tests();
    nesting_tests();
}
