/* Custo de um acesso a periferico. MODO 1: le TIM2->CNT (muda a cada leitura: nada se pula); 2: escreve TIM2->CCR1 (registro
 * comum, sem efeito fora do timer); 3: le e escreve alternados. 65536 acessos por linha [V], em centesimos de ciclo por acesso. */
#include "selftest.h"
#define TIM2 0x40000000u
#define CNT REG(TIM2 + 0x24)
#define CCR1 REG(TIM2 + 0x34)
#define CR1T REG(TIM2 + 0x00)
#define ARR REG(TIM2 + 0x2C)

int main(void)
{
    cycles_init(); clock_168mhz(); tick_init(); console_init();
    RCC_APB1ENR |= 1u; ARR = 0xFFFFFFFFu; CR1T = 1u;
    say("[BENCH] acesso modo %d", MODO);
    uint32_t sum = 0;
    for (;;) {
        const uint32_t start = cycles_now();
        for (uint32_t i = 0; i < 65536u; i += 8) {
            if (MODO == 1) { sum += CNT; sum += CNT; sum += CNT; sum += CNT; sum += CNT; sum += CNT; sum += CNT; sum += CNT; }
            else if (MODO == 2) { CCR1 = i; CCR1 = i + 1; CCR1 = i + 2; CCR1 = i + 3; CCR1 = i + 4; CCR1 = i + 5; CCR1 = i + 6; CCR1 = i + 7; }
            else { sum += CNT; CCR1 = sum; sum += CNT; CCR1 = sum; sum += CNT; CCR1 = sum; sum += CNT; CCR1 = sum; }
        }
        say("[V] %lu %lu", (cycles_now() - start) / 655u, sum & 1u);
    }
}
