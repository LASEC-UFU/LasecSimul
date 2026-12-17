/* Interrupções periódicas: o TIM2 interrompe a KHZ kHz; o tratador conta e limpa a flag; o resto do tempo a CPU dorme em WFI.
 * Uma linha [V] a cada 4.096 interrupções, em centésimos de ciclo por interrupção (168.000 / KHZ, se o tempo está certo). */
#include "selftest.h"
#define TIM2 0x40000000u
#define TIM_CR1 REG(TIM2 + 0x00)
#define TIM_DIER REG(TIM2 + 0x0C)
#define TIM_SR REG(TIM2 + 0x10)
#define TIM_PSC REG(TIM2 + 0x28)
#define TIM_ARR REG(TIM2 + 0x2C)
static volatile uint32_t count;
static void tick2(void) { TIM_SR = 0; count++; }
int main(void)
{
    cycles_init(); clock_168mhz(); tick_init(); console_init();
    RCC_APB1ENR |= 1u;
    TIM_PSC = 0; TIM_ARR = 84000u / KHZ - 1u; /* o TIM2 conta a 84 MHz (APB1 x 2) */
    TIM_DIER = 1u; irq_on(28, tick2); TIM_CR1 = 1u;
    say("[BENCH] irq %d kHz", KHZ);
    for (;;) {
        const uint32_t start = cycles_now(), from = count;
        while (count - from < 4096u) { __asm volatile("wfi"); }
        say("[V] %lu", (cycles_now() - start) / 41u);
    }
}
