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
 *   MODO 6  só recebe (de outra placa no PA3), por polling, carimbando cada byte como no modo 1 */
#include "selftest.h"
#ifndef MODO
#define MODO 1
#endif
#define BLOCO 1000u

static uint32_t last, sum, lo, hi, hash, count, errors, block;
static uint8_t expected;

static void got(uint8_t byte, uint32_t sr)
{
    const uint32_t now = cycles_now(), delta = now - last;
    last = now;
    if (count) {
        sum += delta;
        lo = delta < lo ? delta : lo;
        hi = delta > hi ? delta : hi;
    }
    hash = (hash ^ delta) * 16777619u;
    hash = (hash ^ byte) * 16777619u;
    if (byte != expected || (sr & (USART_SR_ORE | USART_SR_FE))) errors++;
    expected = (uint8_t)(byte + 1);
    if (++count == BLOCO) {
        say("[V] %lu n=%lu soma=%lu min=%lu max=%lu hash=%08lx erros=%lu", block++, count, sum, lo, hi, hash, errors);
        count = 0; sum = 0; lo = 0xFFFFFFFFu; hi = 0; hash = 2166136261u; errors = 0;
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
