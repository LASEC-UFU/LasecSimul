/* As interrupcoes, como o CubeMX as gera: o SysTick do HAL e o botao. */
#include "stm32f4xx_hal.h"

void SysTick_Handler(void) { HAL_IncTick(); }
void EXTI15_10_IRQHandler(void) { HAL_GPIO_EXTI_IRQHandler(GPIO_PIN_13); }
