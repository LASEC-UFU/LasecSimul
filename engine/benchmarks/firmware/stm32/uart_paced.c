/* Monitor-injected bytes: actual guest data and inter-byte cycle accounting.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "selftest.h"
int main(void)
{
    cycles_init(); clock_168mhz(); tick_init(); console_init();
    USART_CR1(USART1_BASE) &= ~USART_CR1_RXNEIE;
    say("[PACED_READY]");
    __asm volatile("cpsid i");
    uint32_t last = 0, sum = 0, lo = UINT32_MAX, hi = 0, errors = 0;
    for (unsigned i = 0; i < 1024; ++i) {
        uint32_t sr;
        do { sr = USART_SR(USART1_BASE); } while (!(sr & USART_SR_RXNE));
        uint32_t data = USART_DR(USART1_BASE), now = cycles_now();
        if (data != ((i * 29u + 7u) & 255u) || (sr & (USART_SR_ORE | USART_SR_FE | USART_SR_NF | USART_SR_PE))) ++errors;
        if (i) {
            uint32_t delta = now - last;
            sum += delta;
            if (delta < lo) lo = delta;
            if (delta > hi) hi = delta;
        }
        last = now;
    }
    /* With PCLK2=84MHz and CPU=168MHz, ten bits take BRR*20 cycles.
     * End-point polling quantization may perturb the observed sum slightly. */
    uint32_t expected = 1023u * (USART_BRR(USART1_BASE) & 65535u) * 20u;
    say("[PACED] n=1024 errors=%lu sum=%lu min=%lu max=%lu expected=%lu", errors, sum, lo, hi, expected);
    say("[PRONTO]");
    for (;;) __asm volatile("wfi");
}
