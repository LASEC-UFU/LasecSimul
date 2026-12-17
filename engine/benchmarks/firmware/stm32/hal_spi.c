#include <stdio.h>
#include <string.h>
#include "stm32f4xx_hal.h"
UART_HandleTypeDef serial; SPI_HandleTypeDef spi; static uint8_t frame[4096];
void SysTick_Handler(void) { HAL_IncTick(); }
static void print(const char *t) { HAL_UART_Transmit(&serial, (const uint8_t *)t, strlen(t), 100); }
int main(void)
{
    HAL_Init();
    RCC_OscInitTypeDef osc = {.OscillatorType = RCC_OSCILLATORTYPE_HSE, .HSEState = RCC_HSE_ON, .PLL = {.PLLState = RCC_PLL_ON, .PLLSource = RCC_PLLSOURCE_HSE, .PLLM = 8, .PLLN = 336, .PLLP = RCC_PLLP_DIV2, .PLLQ = 7}};
    RCC_ClkInitTypeDef clk = {.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2, .SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK, .AHBCLKDivider = RCC_SYSCLK_DIV1, .APB1CLKDivider = RCC_HCLK_DIV4, .APB2CLKDivider = RCC_HCLK_DIV2};
    __HAL_RCC_PWR_CLK_ENABLE(); HAL_RCC_OscConfig(&osc); HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_5);
    __HAL_RCC_GPIOA_CLK_ENABLE(); __HAL_RCC_USART1_CLK_ENABLE(); __HAL_RCC_SPI1_CLK_ENABLE();
    GPIO_InitTypeDef pin = {.Pin = GPIO_PIN_9 | GPIO_PIN_10, .Mode = GPIO_MODE_AF_PP, .Pull = GPIO_PULLUP, .Speed = GPIO_SPEED_FREQ_VERY_HIGH, .Alternate = GPIO_AF7_USART1}; HAL_GPIO_Init(GPIOA, &pin);
    pin = (GPIO_InitTypeDef){.Pin = GPIO_PIN_5 | GPIO_PIN_7, .Mode = GPIO_MODE_AF_PP, .Speed = GPIO_SPEED_FREQ_VERY_HIGH, .Alternate = GPIO_AF5_SPI1}; HAL_GPIO_Init(GPIOA, &pin);
    pin = (GPIO_InitTypeDef){.Pin = GPIO_PIN_1 | GPIO_PIN_3 | GPIO_PIN_4, .Mode = GPIO_MODE_OUTPUT_PP}; HAL_GPIO_Init(GPIOA, &pin);
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_1 | GPIO_PIN_3, 1); HAL_GPIO_WritePin(GPIOA, GPIO_PIN_4, 0);
    serial.Instance = USART1; serial.Init = (UART_InitTypeDef){.BaudRate = 115200, .Mode = UART_MODE_TX_RX}; HAL_UART_Init(&serial);
    spi.Instance = SPI1; spi.Init = (SPI_InitTypeDef){.Mode = SPI_MODE_MASTER, .Direction = SPI_DIRECTION_2LINES, .DataSize = SPI_DATASIZE_8BIT, .NSS = SPI_NSS_SOFT, .BaudRatePrescaler = BR << 3, .CRCPolynomial = 7}; HAL_SPI_Init(&spi);
    static const uint8_t on[] = {0x11, 0x29, 0x2C};
    for (int i = 0; i < 3; i++) { HAL_GPIO_WritePin(GPIOA, GPIO_PIN_3, 0); HAL_SPI_Transmit(&spi, (uint8_t *)&on[i], 1, 10); HAL_GPIO_WritePin(GPIOA, GPIO_PIN_3, 1); HAL_Delay(2); }
    for (uint32_t i = 0; i < sizeof frame; i++) frame[i] = i * 37 >> 3;
    CoreDebug->DEMCR |= 1 << 24; DWT->CYCCNT = 0; DWT->CTRL |= 1;
    print("[BENCH] hal\r\n"); char t[40];
    for (;;) { uint32_t s = DWT->CYCCNT; for (int i = 0; i < 16; i++) HAL_SPI_Transmit(&spi, frame, sizeof frame, 1000); s = DWT->CYCCNT - s; snprintf(t, sizeof t, "[V] %lu\r\n", s / 655); print(t); }
}
