/* As interrupcoes, como o CubeMX as gera (stm32f4xx_it.c): cada uma chama o tratador do HAL. O SysTick tambem vira o LED
 * de PC12 a cada milissegundo, depois que o autoteste acaba. */
#include <stdbool.h>
#include "stm32f4xx_hal.h"

extern UART_HandleTypeDef console, uart2;
extern SPI_HandleTypeDef spi2;
extern DMA_HandleTypeDef adc_dma;
extern volatile bool blink;

void SysTick_Handler(void)
{
    HAL_IncTick();
    if (blink) GPIOC->BSRR = (GPIOC->ODR & GPIO_PIN_12) ? (uint32_t)GPIO_PIN_12 << 16 : GPIO_PIN_12;
}
void EXTI1_IRQHandler(void) { HAL_GPIO_EXTI_IRQHandler(GPIO_PIN_1); }
void EXTI15_10_IRQHandler(void) { HAL_GPIO_EXTI_IRQHandler(GPIO_PIN_13); }
void USART1_IRQHandler(void) { HAL_UART_IRQHandler(&console); }
void USART2_IRQHandler(void) { HAL_UART_IRQHandler(&uart2); }
void SPI2_IRQHandler(void) { HAL_SPI_IRQHandler(&spi2); }
void DMA2_Stream0_IRQHandler(void) { HAL_DMA_IRQHandler(&adc_dma); }
