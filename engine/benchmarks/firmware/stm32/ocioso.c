/* Ocioso: anuncia [BENCH] e dorme em WFI; o SysTick acorda a 1 kHz (como HAL_Delay). */
#include "selftest.h"
int main(void)
{
    cycles_init(); clock_168mhz(); tick_init(); console_init();
    say("[BENCH] ocioso");
    for (;;) { __asm volatile("wfi"); }
}
