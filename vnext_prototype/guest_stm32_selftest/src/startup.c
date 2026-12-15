/* Partida do STM32F405: tabela de vetores (16 do nucleo + 82 do chip), .data copiada da flash, .bss zerada, FPU ligada. */
#include <stdint.h>
#include "stm32f405.h"

extern uint32_t _estack, _sidata, _sdata, _edata, _sbss, _ebss;
int main(void);
void Reset_Handler(void);
void SysTick_Handler(void);
void USART1_IRQHandler(void);
void EXTI1_IRQHandler(void);
void EXTI15_10_IRQHandler(void);

void Default_Handler(void) { for (;;) {} }
#define WEAK __attribute__((weak, alias("Default_Handler")))
void HardFault_Handler(void) WEAK;
void SysTick_Handler(void) WEAK;
void USART1_IRQHandler(void) WEAK;
void EXTI1_IRQHandler(void) WEAK;
void EXTI15_10_IRQHandler(void) WEAK;

/* Todos os IRQs no tratador padrao, e depois os usados: a segunda atribuicao e intencional. */
#pragma GCC diagnostic ignored "-Woverride-init"
__attribute__((section(".isr_vector"), used)) void (*const vectors[16 + 82])(void) = {
    [0] = (void (*)(void))&_estack,
    [1] = Reset_Handler,
    [2] = Default_Handler,   /* NMI */
    [3] = HardFault_Handler,
    [4 ... 14] = Default_Handler,
    [15] = SysTick_Handler,
    [16 ... 16 + 81] = Default_Handler,
    [16 + 7] = EXTI1_IRQHandler,
    [16 + 37] = USART1_IRQHandler,
    [16 + 40] = EXTI15_10_IRQHandler,
};

void Reset_Handler(void)
{
    SCB_CPACR |= 0xFu << 20; /* CP10 e CP11: o codigo foi compilado com FPU */
    for (uint32_t *src = &_sidata, *dst = &_sdata; dst < &_edata;) *dst++ = *src++;
    for (uint32_t *dst = &_sbss; dst < &_ebss;) *dst++ = 0;
    main();
    for (;;) {}
}
