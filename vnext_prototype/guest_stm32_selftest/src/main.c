/* Autoteste do STM32F405 (docs/79): cada teste usa um periferico como um programa de aluno usa, com o sinal dando a volta
 * pelo circuito (fios entre pinos, um botao). scripts/test-mcu-board.mjs monta o circuito (scripts/lib/stm32-board.mjs) e
 * confere as linhas que saem na USART1 e o que so' se ve de fora.
 *
 * Fios: PB0-PB1, PA2-PA3 (USART2 nela mesma), os de timers.c, spi.c, i2c.c e adc.c. PC12: LED, 1 kHz. PC13: botao para o GND. PA9/PA10: a USART1 do script. */
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "selftest.h"

static volatile uint32_t presses;
#define READY_MAGIC 0x600DF00Du /* em boot_magic: o autoteste ja' passou, e o reset que vier e' de fora */
__attribute__((section(".noinit"))) static uint32_t boot_magic;

/* Para o depurador (scripts/test-stm32-gdb.mjs): uma escrita em r0 do valor de r1, num passo, sem as escritas de memoria
 * do GDB, que nao chegam aos registradores. */
__attribute__((naked, noinline)) void poke(void) { __asm__ volatile("str r1, [r0]\n bx lr"); }

/* ------------------------------------------------------------------ a USART2 com o TX ligado no RX */

static void uart2_init(uint32_t baud, uint32_t cr1, uint32_t stop)
{
    RCC_APB1ENR |= RCC_APB1ENR_USART2EN;
    GPIO_AFRL(PORT_A) = (GPIO_AFRL(PORT_A) & ~(0xFFu << 8)) | (0x77u << 8); /* AF7 em PA2 e PA3 */
    pin_mode(PORT_A, 2, MODE_AF);
    pin_mode(PORT_A, 3, MODE_AF);
    USART_CR1(USART2_BASE) = 0;
    USART_BRR(USART2_BASE) = (pclk1 + baud / 2) / baud;
    USART_CR2(USART2_BASE) = stop << 12;
    USART_CR1(USART2_BASE) = cr1 | USART_CR1_UE | USART_CR1_TE | USART_CR1_RE;
    WAIT(USART_SR(USART2_BASE) & USART_SR_TC, 10000000);
}

/* Manda `count` dados e confere o que voltou pelo fio; o tempo total confere o baud com o SysTick. */
static void uart2_test(const char *name, uint32_t baud, uint32_t cr1, uint32_t stop, uint32_t mask, unsigned bits)
{
    uart2_init(baud, cr1, stop);
    const uint32_t count = baud >= 115200 ? 200 : 40;
    uint32_t wrong = 0, errors = 0, received = 0, first = 0; /* first: o SR do primeiro erro e quantos dados vieram antes */
    const uint32_t cycles = cycles_now();
    for (uint32_t sent = 0; received < count;) {
        const uint32_t status = USART_SR(USART2_BASE);
        if (status & (USART_SR_ORE | USART_SR_FE | USART_SR_PE | USART_SR_NF)) {
            if (!errors++) first = status << 16 | received;
        }
        if (status & USART_SR_RXNE) {
            if ((USART_DR(USART2_BASE) & mask) != ((received * 7u + 0x15u) & mask)) wrong++;
            received++;
        }
        if (sent < count && (status & USART_SR_TXE)) USART_DR(USART2_BASE) = (sent++ * 7u + 0x15u) & mask;
        if (cycles_now() - cycles > hclk / 2) break;
    }
    const uint32_t us = (cycles_now() - cycles) / (hclk / 1000000u);
    const uint32_t expected = (uint32_t)((uint64_t)count * bits * 1000000u / baud);
    const bool on_time = us + us / 50 >= expected && us <= expected + expected / 50 + 200;
    report(name, received == count && !wrong && !errors && on_time, "%lu de %lu, %lu errados, %lu com erro (%08lx), %lu us (esperado %lu)",
           received, count, wrong, errors, first, us, expected);
}

/* Sem ler o DR a tempo, o segundo byte se perde e o ORE fica ate' ler SR e depois DR. */
static void uart2_overrun(void)
{
    uart2_init(115200, 0, 0);
    for (int i = 0; i < 3; i++) {
        while (!(USART_SR(USART2_BASE) & USART_SR_TXE)) {}
        USART_DR(USART2_BASE) = 'A' + i;
    }
    while (!(USART_SR(USART2_BASE) & USART_SR_TC)) {}
    delay_ms(1);
    const uint32_t before = USART_SR(USART2_BASE), kept = USART_DR(USART2_BASE), after = USART_SR(USART2_BASE);
    report("uart_overrun", (before & USART_SR_ORE) && kept == 'A' && !(after & (USART_SR_ORE | USART_SR_RXNE)),
           "SR=%03lx ficou '%c', depois SR=%03lx", before, (char)kept, after);
}

/* ------------------------------------------------------------------ Esperas que contam as voltas
 *
 * while (!(SR & FLAG) && --n); -- a espera com limite de quase todo programa sem HAL. O QEMU do LasecSimul nao executa as
 * voltas em que nada muda (accel/tcg/cputlb.c): a conta, o fim e o tempo tem de sair os mesmos de quem as executa. */
typedef volatile uint32_t *Register;
__attribute__((noinline)) static uint32_t wait_down(Register sr, uint32_t mask, uint32_t n)
{
    while (!(*sr & mask) && --n) {}
    return n;
}
__attribute__((noinline)) static uint32_t wait_up(Register sr, uint32_t mask, uint32_t limit)
{
    uint32_t i = 0;
    while (i < limit && !(*sr & mask)) i++;
    return i;
}
__attribute__((noinline)) static int32_t wait_steps(Register sr, uint32_t mask, int32_t from, int32_t limit)
{
    while (from <= limit && !(*sr & mask)) from += 7; /* passa do limite sem cair nele, e cruza o zero */
    return from;
}
/* No meio do caminho uma volta faz outra coisa: as que vem antes e depois dela sao iguais. */
__attribute__((noinline)) static uint32_t wait_marked(Register sr, uint32_t mask, uint32_t n, uint32_t mark)
{
    uint32_t seen = 0;
    while (!(*sr & mask) && --n)
        if (n == mark) seen += n;
    return seen;
}

static uint32_t cycles_of(uint32_t (*wait)(Register, uint32_t, uint32_t), uint32_t n, uint32_t *result)
{
    const uint32_t start = cycles_now();
    *result = wait(&USART_SR(USART2_BASE), USART_SR_RXNE, n);
    return cycles_now() - start;
}

static void counted_loops(void)
{
    uart2_init(9600, 0, 0);
    while (!(USART_SR(USART2_BASE) & USART_SR_TC)) {}
    __asm volatile("cpsid i"); /* o SysTick entraria na conta */
    bool ok = true;
    uint32_t pass[2], off[2], left;
    for (int way = 0; way < 2; way++) {
        uint32_t (*const wait)(Register, uint32_t, uint32_t) = way ? wait_up : wait_down;
        const uint32_t a = cycles_of(wait, 1000, &left);
        ok = ok && left == (way ? 1000u : 0u);
        const uint32_t b = cycles_of(wait, 2000, &left);
        ok = ok && left == (way ? 2000u : 0u);
        pass[way] = (b - a) / 1000u;
        const uint32_t c = cycles_of(wait, 200000, &left), expected = a + 199000u * pass[way];
        ok = ok && left == (way ? 200000u : 0u);
        off[way] = c > expected ? c - expected : expected - c;
        ok = ok && pass[way] >= 4 && off[way] <= 16;
    }
    const int32_t end = wait_steps(&USART_SR(USART2_BASE), USART_SR_RXNE, -100000, 100000);
    const uint32_t marked = wait_marked(&USART_SR(USART2_BASE), USART_SR_RXNE, 60000, 4321);
    ok = ok && end == 100004 && marked == 4321;

    /* E a bandeira que chega: o TC, 10 bits a 9600 depois do DR. As voltas dizem quanto durou. */
    const uint32_t bits = 10u * ((hclk + 4800u) / 9600u);
    const uint32_t start = cycles_now();
    USART_DR(USART2_BASE) = 0x55;
    left = wait_down(&USART_SR(USART2_BASE), USART_SR_TC, 1000000);
    const uint32_t took = cycles_now() - start, counted = (1000000u - left) * pass[0];
    __asm volatile("cpsie i");
    const uint32_t late = took - bits, apart = took > counted ? took - counted : counted - took;
    ok = ok && left != 0 && took >= bits && late < 2000 && apart < 2000;
    report("espera_contada", ok, "%lu e %lu ciclos por volta (fora por %lu e %lu), passo 7 parou em %ld, marca %lu; TC em %lu ciclos, %lu contados (%lu)",
           pass[0], pass[1], off[0], off[1], end, marked, took, counted, bits);
}

/* ------------------------------------------------------------------ GPIO e EXTI */

static bool input(int port, int pin) { return (GPIO_IDR(port) >> pin) & 1u; }

static void gpio_tests(void)
{
    pin_mode(PORT_B, 1, MODE_IN);
    pin_mode(PORT_B, 0, MODE_OUT);
    GPIO_BSRR(PORT_B) = 1u << 0;
    const bool high = input(PORT_B, 1) && input(PORT_B, 0);
    GPIO_BSRR(PORT_B) = 1u << 16;
    const bool low = !input(PORT_B, 1) && !input(PORT_B, 0);
    GPIO_BSRR(PORT_B) = (1u << 0) | (1u << 16); /* os dois juntos: o set ganha */
    const bool both = input(PORT_B, 1);
    BITBAND_PERIPH(GPIO_BASE(PORT_B) + 0x14, 0) = 0;
    const bool banded = !input(PORT_B, 1);
    report("gpio", high && low && both && banded, "alto=%d baixo=%d set_ganha=%d bitband=%d", high, low, both, banded);

    /* dreno aberto: em 1 solta o pino, e quem decide e' o resistor interno da outra ponta */
    GPIO_OTYPER(PORT_B) |= 1u << 0;
    GPIO_BSRR(PORT_B) = 1u << 0;
    pull(PORT_B, 1, PULL_UP);
    const bool up = input(PORT_B, 1);
    pull(PORT_B, 1, PULL_DOWN);
    const bool down = !input(PORT_B, 1);
    pull(PORT_B, 1, PULL_UP);
    GPIO_BSRR(PORT_B) = 1u << 16;
    const bool sinks = !input(PORT_B, 1);
    GPIO_OTYPER(PORT_B) &= ~(1u << 0);
    pull(PORT_B, 1, PULL_NONE);
    report("dreno_aberto_e_pulls", up && down && sinks, "pull_up=%d pull_down=%d dreno=%d", up, down, sinks);

    /* modo analogico: a entrada digital fica desligada e le 0, com o pino em 1 */
    GPIO_BSRR(PORT_B) = 1u << 0;
    pin_mode(PORT_B, 1, MODE_ANALOG);
    const bool off = !input(PORT_B, 1);
    pin_mode(PORT_B, 1, MODE_IN);
    report("modo_analogico", off && input(PORT_B, 1), "analogico=%d entrada=%d", !off, input(PORT_B, 1));

    /* sem o clock da porta no RCC, ela nao guarda nada e le 0 */
    RCC_AHB1ENR &= ~(1u << 4);
    GPIO_MODER(PORT_E) = 0x55555555u;
    const uint32_t without = GPIO_MODER(PORT_E);
    RCC_AHB1ENR |= 1u << 4;
    const uint32_t with = GPIO_MODER(PORT_E);
    report("clock_da_porta", without == 0 && with == 0, "desligado=%08lx ligado=%08lx", without, with);

    /* LCKR: a chave 1-0-1 trava o modo do PE3 ate' o reset */
    GPIO_LCKR(PORT_E) = (1u << 16) | (1u << 3);
    GPIO_LCKR(PORT_E) = 1u << 3;
    GPIO_LCKR(PORT_E) = (1u << 16) | (1u << 3);
    GPIO_MODER(PORT_E) = 0x000000FFu;
    report("lckr", GPIO_MODER(PORT_E) == 0x3Fu && (GPIO_LCKR(PORT_E) >> 16) == 1u, "MODER=%08lx LCKR=%08lx", GPIO_MODER(PORT_E),
           GPIO_LCKR(PORT_E));
}

static volatile uint32_t edges;
void EXTI1_IRQHandler(void)
{
    EXTI_PR = 1u << 1;
    edges++;
}
void EXTI15_10_IRQHandler(void)
{
    if (EXTI_PR & (1u << 13)) {
        EXTI_PR = 1u << 13;
        presses++;
    }
}

static uint32_t pulses(uint32_t rising, uint32_t falling)
{
    EXTI_RTSR = (EXTI_RTSR & ~2u) | rising << 1;
    EXTI_FTSR = (EXTI_FTSR & ~2u) | falling << 1;
    edges = 0;
    for (int i = 0; i < 10; i++) {
        GPIO_BSRR(PORT_B) = 1u << 0;
        for (volatile int wait = 0; wait < 20; wait++) {}
        GPIO_BSRR(PORT_B) = 1u << 16;
        for (volatile int wait = 0; wait < 20; wait++) {}
    }
    return edges;
}

static void exti_tests(void)
{
    RCC_APB2ENR |= RCC_APB2ENR_SYSCFGEN;
    GPIO_BSRR(PORT_B) = 1u << 16;
    SYSCFG_EXTICR(0) = (SYSCFG_EXTICR(0) & ~0xF0u) | 0x10u; /* EXTI1 = PB1 */
    EXTI_PR = 2u;
    EXTI_IMR |= 2u;
    NVIC_ISER(0) = 1u << 7;
    const uint32_t rising = pulses(1, 0), falling = pulses(0, 1), both = pulses(1, 1), none = pulses(0, 0);
    report("exti_bordas", rising == 10 && falling == 10 && both == 20 && none == 0, "subida=%lu descida=%lu duas=%lu nenhuma=%lu",
           rising, falling, both, none);

    /* mascarada ela fica pendente, e desmascarar a atende; o SWIER pede por programa */
    EXTI_IMR &= ~2u;
    const uint32_t masked = pulses(1, 0);
    const bool pending = EXTI_PR & 2u;
    EXTI_IMR |= 2u;
    for (volatile int wait = 0; wait < 20; wait++) {}
    const uint32_t unmasked = edges;
    EXTI_SWIER = 2u;
    for (volatile int wait = 0; wait < 20; wait++) {}
    report("exti_pendente", masked == 0 && pending && unmasked == 1 && edges == 2, "mascarada=%lu pendente=%d depois=%lu swier=%lu",
           masked, pending, unmasked, edges - unmasked);
    EXTI_IMR &= ~2u;
}

/* Os dois relogios do SysTick, contra o contador de ciclos: o do processador e o HCLK/8. */
static uint32_t ten_ticks(void)
{
    uint32_t from = ms;
    while (ms == from) {}
    const uint32_t cycles = cycles_now();
    from = ms;
    while (ms - from < 10) {}
    return cycles_now() - cycles;
}
static void systick_test(void)
{
    const uint32_t core = ten_ticks();
    SYST_CSR = 3u;
    const uint32_t eighth = ten_ticks();
    tick_init();
    const uint32_t expected = hclk / 100u;
    report("systick", core - expected + 500 < 1000 && eighth - 8 * expected + 500 < 1000, "10 ticks: %lu e %lu ciclos (esperado %lu e %lu)",
           core, eighth, expected, 8 * expected);
}

/* O WFI dorme ate' a proxima interrupcao, sem perder nenhuma. */
static void wfi_test(void)
{
    uint32_t woke = 0;
    const uint32_t start = ms, cycles = cycles_now();
    while (ms - start < 50) {
        __asm__ volatile("wfi");
        woke++;
    }
    const uint32_t us = (cycles_now() - cycles) / (hclk / 1000000u);
    report("wfi", woke >= 49 && woke <= 60 && us > 49000 && us <= 50100, "%lu despertares em %lu us (esperado 50000)", woke, us);
}

/* ------------------------------------------------------------------ o nucleo */

static void fpu_test(void)
{
    /* VFMA arredonda uma vez so': (1 + 2^-12)^2 - 1 - 2^-11 = 2^-24 exato; com dois arredondamentos da' 0 */
    volatile float a = 1.0f + 0x1p-12f, c = -(1.0f + 0x1p-11f);
    float fused = c;
    __asm__ volatile("vfma.f32 %0, %1, %1" : "+t"(fused) : "t"(a));
    volatile float x = 2.0f;
    float root;
    __asm__ volatile("vsqrt.f32 %0, %1" : "=t"(root) : "t"(x));
    report("fpu", fused == 0x1p-24f && root > 1.41421f && root < 1.41422f, "fma=%ld/2^40 raiz=%ld/10^5",
           (long)(fused * 0x1p40f), (long)(root * 100000.0f));
}

static void nvic_test(void)
{
    /* BASEPRI segura o que tem prioridade igual ou menor; 4 bits de prioridade no chip */
    NVIC_IPR(7) = 0xFFu;
    const uint8_t implemented = NVIC_IPR(7);
    NVIC_IPR(7) = 0x80u;
    EXTI_IMR |= 2u;
    edges = 0;
    __asm__ volatile("msr basepri, %0" : : "r"(0x80u));
    EXTI_SWIER = 2u;
    for (volatile int wait = 0; wait < 20; wait++) {}
    const uint32_t held = edges;
    __asm__ volatile("msr basepri, %0\n isb" : : "r"(0u));
    for (volatile int wait = 0; wait < 20; wait++) {}
    report("nvic_prioridade", implemented == 0xF0u && held == 0 && edges == 1, "bits=%02x retida=%lu depois=%lu", implemented, held, edges);
    EXTI_IMR &= ~2u;
}

/* ------------------------------------------------------------------ principal */

/* Depois do autoteste: o LED, o botao e o eco da serial. Um '!' trava o nucleo (Lockup), como um defeito que falha
 * dentro do HardFault; so' o NRST o tira dai. */
__attribute__((noreturn)) static void ready_loop(void)
{
    RCC_AHB1ENR |= RCC_AHB1ENR_GPIOCEN;
    RCC_APB2ENR |= RCC_APB2ENR_SYSCFGEN;
    pin_mode(PORT_C, 12, MODE_OUT);
    /* o botao no PC13, com o resistor interno, pela interrupcao da descida */
    pull(PORT_C, 13, PULL_UP);
    SYSCFG_EXTICR(3) = (SYSCFG_EXTICR(3) & ~0xF0u) | 0x20u; /* EXTI13 = PC13 */
    delay_ms(1);
    EXTI_FTSR |= 1u << 13;
    EXTI_PR = 1u << 13;
    EXTI_IMR |= 1u << 13;
    NVIC_ISER(40 / 32) = 1u << (40 % 32);
    blink = true;
    boot_magic = READY_MAGIC;
    say("[PRONTO]");

    uint32_t told = 0;
    for (;;) {
        __asm__ volatile("wfi");
        if (presses != told) {
            told = presses;
            say("[BOTAO] %lu", told);
        }
        const uint32_t errors = console_errors();
        if (errors) say("[SERIAL] %lu erros", errors);
        for (int got; (got = console_getc()) >= 0;) {
            char echo[2] = {(char)got, 0};
            if (echo[0] == '!') {
                say("[TRAVANDO]");
                while (!(USART_SR(USART1_BASE) & USART_SR_TC)) {}
                __asm__ volatile("cpsid f\n udf #0"); /* com FAULTMASK, a falha nao tem para onde subir */
            }
            if (echo[0] >= 'a' && echo[0] <= 'z') echo[0] -= 32;
            put(echo);
        }
    }
}

int main(void)
{
    const uint32_t flags = RCC_CSR;
    const bool again = boot_magic == 0xC0DEC0DEu, after_tests = boot_magic == READY_MAGIC;
    __asm__ volatile("" : : "r"(poke)); /* fica no binario para o depurador */
    RCC_CSR |= RCC_CSR_RMVF; /* as causas do proximo reset comecam limpas */

    /* Antes do PLL: o programa que nao configura o relogio roda no HSI, 16 MHz. */
    cycles_init();
    tick_init();
    console_init();
    if (!again && !after_tests) {
        say("[INICIO] STM32F405");
        const uint32_t from = ms;
        for (int i = 0; i < 115; i++) put("."); /* 115 bytes a 115200: 9,98 ms */
        while (!(USART_SR(USART1_BASE) & USART_SR_TC)) {}
        const uint32_t spent = ms - from;
        say("");
        report("relogio_hsi", (RCC_CFGR & RCC_CFGR_SWS_MASK) == 0 && spent >= 9 && spent <= 11, "115 bytes em %lu ms a 16 MHz", spent);
    }
    if (after_tests) {
        /* o NRST: a SRAM ficou, e a causa e' so' o pino */
        say("[NRST] RCC_CSR=%08lx, a SRAM %s", flags, flags == RCC_CSR_PINRSTF ? "ficou" : "ficou, mas a causa esta' errada");
    }
    while (!(USART_SR(USART1_BASE) & USART_SR_TC)) {}
    const char *clock_error = clock_168mhz();
    tick_init();
    console_init();
    if (after_tests) ready_loop();

    if (!again) {
        report("relogio_pll", clock_error == 0, "%s", clock_error ? clock_error : "168 MHz pelo PLL do HSE");
        boot_magic = 0xC0DEC0DEu;
        say("[REINICIO]");
        while (!(USART_SR(USART1_BASE) & USART_SR_TC)) {}
        SCB_AIRCR = 0x05FA0004u; /* SYSRESETREQ, o NVIC_SystemReset() */
        for (;;) {}
    }
    boot_magic = 0;
    report("reinicio", flags == (RCC_CSR_SFTRSTF | RCC_CSR_PINRSTF), "RCC_CSR=%08lx", flags);

    RCC_AHB1ENR |= RCC_AHB1ENR_GPIOBEN | RCC_AHB1ENR_GPIOCEN;
    pin_mode(PORT_C, 12, MODE_OUT);
    gpio_tests();
    exti_tests();
    nvic_test();
    systick_test();
    wfi_test();
    fpu_test();
    core_tests();
    uart2_test("uart_115200_8N1", 115200, 0, 0, 0xFF, 10);
    uart2_test("uart_921600_8E2", 921600, USART_CR1_M | USART_CR1_PCE, 2, 0xFF, 12);
    uart2_test("uart_9600_7O1", 9600, USART_CR1_PCE | USART_CR1_PS, 0, 0x7F, 10);
    uart2_test("uart_57600_9N1", 57600, USART_CR1_M, 0, 0x1FF, 11);
    uart2_overrun();
    counted_loops();
    timer_tests();
    spi_tests();
    i2c_tests();
    adc_tests();
    ready_loop();
}
