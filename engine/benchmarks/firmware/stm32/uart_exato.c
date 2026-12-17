/* Teste diferencial da UART (docs/85): a USART2 manda e recebe pelo fio PA2-PA3 a 115200, e cada byte que chega é carimbado
 * com o contador de ciclos no instante em que o firmware o vê. A cada BLOCO bytes, uma linha
 *   [V] <bloco> n=<bytes> soma=<ciclos> min=<ciclos> max=<ciclos> hash=<hash dos intervalos e bytes> erros=<ORE+FE+trocados>
 * Duas versões do simulador que entregam os bytes nos mesmos instantes do chip dão as mesmas linhas.
 *   MODO 1  fluxo contínuo: TXE manda o próximo, RXNE lê (o bench-uart)
 *   MODO 2  um byte por vez, com uma pausa pseudoaleatória (0 a ~3 quadros) depois de cada eco: a linha em repouso
 *   MODO 3  recepção por interrupção (RXNEIE), envio contínuo por polling
 *   MODO 4  só envia, sem parar (um Serial.print contínuo; o receptor ligado, o fio que for): uma linha a cada BLOCO*10
 *           bytes com os ciclos que levaram
 *   MODO 5  o 4 com uma interrupção de pino armada (a EXTI0 no PA0, um botão que nunca é apertado)
 *   MODO 6  só recebe (de outra placa no PA3), por polling, carimbando cada byte como no modo 1
 *   MODO 7  (placa A) vira o PA2 como GPIO a intervalos pseudoaleatórios de 10 a 200 us
 *   MODO 8  (placa B) EXTI no PA3, nas duas bordas: a interrupção carimba cada borda (blocos de 200, guardados e impressos
 *           no fim, como no 6) */
#include "selftest.h"
#ifndef MODO
#define MODO 1
#endif
#if MODO == 8
#define BLOCO 200u
#else
#define BLOCO 1000u
#endif

static uint32_t last, sum, lo, hi, hash, count, errors, block, off; /* off: intervalos a mais de 1/4 de bit do quadro */
#define QUADRO_CICLOS 14582u /* 10 bits de 8.680 ns a 168 MHz */
static uint8_t expected;

static void got(uint8_t byte, uint32_t sr)
{
    const uint32_t now = cycles_now(), delta = now - last;
    last = now;
    if (count) {
        sum += delta;
        if (MODO == 6 && (delta + 364u < QUADRO_CICLOS || delta > QUADRO_CICLOS + 364u)) off++;
        if (MODO == 8 && block >= 5) return;
        lo = delta < lo ? delta : lo;
        hi = delta > hi ? delta : hi;
    }
    hash = (hash ^ delta) * 16777619u;
    hash = (hash ^ byte) * 16777619u;
    if (byte != expected || (sr & (USART_SR_ORE | USART_SR_FE))) errors++;
    expected = (uint8_t)(byte + 1);
    if (++count == BLOCO) {
#if MODO == 6 || MODO == 8
        /* Imprimir leva ~7 ms, e a outra placa segue mandando: guarda os blocos e imprime todos no fim */
        static uint32_t saved[5][8];
        if (block < 5) {
            const uint32_t row[8] = {block, count, sum, lo, hi, hash, errors, off};
            for (int i = 0; i < 8; i++) saved[block][i] = row[i];
        }
        if (++block == 5)
            for (int b = 0; b < 5; b++)
                say("[V] %lu n=%lu soma=%lu min=%lu max=%lu hash=%08lx erros=%lu fora=%lu", saved[b][0], saved[b][1],
                    saved[b][2], saved[b][3], saved[b][4], saved[b][5], saved[b][6], saved[b][7]);
#else
        say("[V] %lu n=%lu soma=%lu min=%lu max=%lu hash=%08lx erros=%lu fora=%lu", block++, count, sum, lo, hi, hash, errors, off);
#endif
        count = 0; sum = 0; lo = 0xFFFFFFFFu; hi = 0; hash = 2166136261u; errors = 0; off = 0;
    }
}

#if MODO == 5
static volatile uint32_t pressed;
static void exti0_irq(void)
{
    EXTI_PR = 1u;
    pressed++;
}
#endif

#if MODO == 8
static void exti3_irq(void)
{
    EXTI_PR = 1u << 3;
    got(expected, 0); /* o "byte" esperado: so' o instante conta */
}
#endif

#if MODO == 3
static void usart2_irq(void)
{
    const uint32_t sr = USART_SR(USART2_BASE);
    if (sr & USART_SR_RXNE) got((uint8_t)USART_DR(USART2_BASE), sr);
}
#endif

int main(void)
{
    cycles_init(); clock_168mhz(); tick_init(); console_init();
#if MODO == 7
    RCC_AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    pin_mode(PORT_A, 2, MODE_OUT);
    say("[BENCH] uart_exato 7");
    for (uint32_t seed = 777u, level = 0;;) {
        seed = seed * 1664525u + 1013904223u;
        for (volatile uint32_t wait = 280u + (seed >> 16) % 5300u; wait; wait--) {} /* ~10 a 200 us a 168 MHz */
        level ^= 1u;
        GPIO_BSRR(PORT_A) = level ? 1u << 2 : 1u << (2 + 16);
    }
#endif
#if MODO == 8
    RCC_AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    RCC_APB2ENR |= RCC_APB2ENR_SYSCFGEN;
    pin_mode(PORT_A, 3, MODE_IN);
    SYSCFG_EXTICR(0) &= ~(0xFu << 12); /* EXTI3 no PA3 */
    lo = 0xFFFFFFFFu; hash = 2166136261u;
    irq_on(9, exti3_irq);
    EXTI_RTSR |= 1u << 3;
    EXTI_FTSR |= 1u << 3;
    say("[BENCH] uart_exato 8");
    last = cycles_now();
    EXTI_IMR |= 1u << 3;
    for (;;) { __asm volatile("wfi"); }
#endif
    RCC_APB1ENR |= RCC_APB1ENR_USART2EN;
    pin_af(PORT_A, 2, 7);
    pin_af(PORT_A, 3, 7);
    USART_BRR(USART2_BASE) = (pclk1 + 115200u / 2) / 115200u;
    lo = 0xFFFFFFFFu; hash = 2166136261u;
#if MODO == 3
    irq_on(38, usart2_irq);
    USART_CR1(USART2_BASE) = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE;
#else
    USART_CR1(USART2_BASE) = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE;
#endif
    say("[BENCH] uart_exato %d", MODO);
    last = cycles_now();
    uint8_t next = 0;
#if MODO == 5
    irq_on(6, exti0_irq);
    EXTI_RTSR |= 1u;
    EXTI_IMR |= 1u;
#endif
#if MODO == 4 || MODO == 5
    for (uint32_t sent = 0, from = cycles_now();;) {
        while (!(USART_SR(USART2_BASE) & USART_SR_TXE)) {}
        USART_DR(USART2_BASE) = next++;
        if (++sent == BLOCO * 10u) {
            const uint32_t now = cycles_now();
            say("[V] %lu n=%lu soma=%lu", block++, sent, now - from);
            sent = 0;
            from = now;
        }
    }
#elif MODO == 2
    uint32_t seed = 12345u;
    for (;;) {
        while (!(USART_SR(USART2_BASE) & USART_SR_TXE)) {}
        USART_DR(USART2_BASE) = next++;
        uint32_t sr;
        while (!((sr = USART_SR(USART2_BASE)) & USART_SR_RXNE)) {}
        got((uint8_t)USART_DR(USART2_BASE), sr);
        seed = seed * 1664525u + 1013904223u;
        for (volatile uint32_t pause = (seed >> 16) % 6000u; pause; pause--) {} /* até ~3 quadros de 168 MHz */
    }
#elif MODO == 6
    (void)next;
    for (;;) {
        const uint32_t sr = USART_SR(USART2_BASE);
        if (sr & USART_SR_RXNE) got((uint8_t)USART_DR(USART2_BASE), sr);
    }
#else
    for (;;) {
        const uint32_t sr = USART_SR(USART2_BASE);
        if (sr & USART_SR_TXE) USART_DR(USART2_BASE) = next++;
#if MODO == 1
        if (sr & USART_SR_RXNE) got((uint8_t)USART_DR(USART2_BASE), sr);
#endif
    }
#endif
}
