/* Busy CPU: reprogram TIM2 with deadlines shorter than the prepared slice.
 * DWT deltas expose a missed horizon without relying on wall-clock speed. */
#include "selftest.h"
#define TIM2 0x40000000u
#define CR1 REG(TIM2 + 0x00)
#define DIER REG(TIM2 + 0x0c)
#define SR REG(TIM2 + 0x10)
#define CNT REG(TIM2 + 0x24)
#define PSC REG(TIM2 + 0x28)
#define ARR REG(TIM2 + 0x2c)
static volatile uint32_t arrived;
static void tick2(void)
{
    arrived = cycles_now();
    CR1 = 0;
    SR = 0;
}
int main(void)
{
    /* ARR=0 disables this timer model; use active periods, including those
     * shorter than interrupt entry. The initial ARR=0 control is retained
     * separately and fails identically in native/retained/owned modes. */
    static const uint32_t periods[] = {2, 3, 5, 8, 13, 31, 84, 127};
    cycles_init(); clock_168mhz(); tick_init(); console_init();
    SYST_CSR = 0;
    RCC_APB1ENR |= 1u;
    PSC = 0; DIER = 1; irq_on(28, tick2);
    say("[BENCH] busy timer rearm");
    for (unsigned p = 0; p < sizeof(periods) / sizeof(periods[0]); ++p) {
        for (unsigned phase = 0; phase < 8; ++phase) {
            CR1 = 0; SR = 0; CNT = 0; ARR = periods[p] - 1;
            arrived = 0;
            for (unsigned i = 0; i < phase; ++i) __asm volatile("nop");
            uint32_t before = cycles_now();
            CR1 = 1;
            unsigned guard = 1000000;
            while (!arrived && --guard) __asm volatile("nop");
            say("[REARM] %lu %u %lu %u", periods[p], phase, arrived - before, guard != 0);
        }
    }
    say("[REARM_DONE]");
    for (;;) __asm volatile("wfi");
}
