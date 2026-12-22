/* Real pinned STM32Cube HAL/CMSIS, no substituted HAL functions.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "stm32f4xx_hal.h"
#ifndef BAD_FLASH
#define BAD_FLASH 0
#endif
#ifndef BAD_VOS
#define BAD_VOS 0
#endif
#define RESULT ((volatile uint32_t *)0x20000000)
void SysTick_Handler(void){HAL_IncTick();}
int main(void){
    RESULT[0]=0x411ce641;RESULT[1]=HAL_GetHalVersion();
    RESULT[2]=HAL_Init();
    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_PWR_VOLTAGESCALING_CONFIG(BAD_VOS?PWR_REGULATOR_VOLTAGE_SCALE2:PWR_REGULATOR_VOLTAGE_SCALE1);
    RCC_OscInitTypeDef osc={0};osc.OscillatorType=RCC_OSCILLATORTYPE_HSE;osc.HSEState=RCC_HSE_ON;
    osc.PLL.PLLState=RCC_PLL_ON;osc.PLL.PLLSource=RCC_PLLSOURCE_HSE;
    osc.PLL.PLLM=25;osc.PLL.PLLN=200;osc.PLL.PLLP=RCC_PLLP_DIV2;osc.PLL.PLLQ=4;
    RESULT[3]=HAL_RCC_OscConfig(&osc);
    RCC_ClkInitTypeDef clock={0};clock.ClockType=RCC_CLOCKTYPE_SYSCLK|RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
    clock.SYSCLKSource=RCC_SYSCLKSOURCE_PLLCLK;clock.AHBCLKDivider=RCC_SYSCLK_DIV1;
    clock.APB1CLKDivider=RCC_HCLK_DIV2;clock.APB2CLKDivider=RCC_HCLK_DIV1;
    RESULT[4]=HAL_RCC_ClockConfig(&clock,BAD_FLASH?FLASH_LATENCY_2:FLASH_LATENCY_3);
    RESULT[5]=SystemCoreClock;RESULT[6]=HAL_RCC_GetHCLKFreq();RESULT[7]=HAL_RCC_GetPCLK1Freq();RESULT[8]=HAL_RCC_GetPCLK2Freq();
    __HAL_RCC_GPIOA_CLK_ENABLE();__HAL_RCC_GPIOC_CLK_ENABLE();GPIO_InitTypeDef gpio={0};
    gpio.Pin=GPIO_PIN_13;gpio.Mode=GPIO_MODE_OUTPUT_PP;gpio.Pull=GPIO_NOPULL;gpio.Speed=GPIO_SPEED_FREQ_HIGH;HAL_GPIO_Init(GPIOC,&gpio);
    gpio.Pin=GPIO_PIN_0;gpio.Mode=GPIO_MODE_INPUT;HAL_GPIO_Init(GPIOA,&gpio);
#if BAD_GPIO_BYTE
    *(volatile uint8_t *)&GPIOC->BSRR=1;
#endif
#if BAD_FLASH_BYTE
    *(volatile uint8_t *)&FLASH->ACR=0xff;
#endif
    RESULT[9]=HAL_GPIO_ReadPin(GPIOA,GPIO_PIN_0);RESULT[10]=HAL_GetTick();
    HAL_GPIO_WritePin(GPIOC,GPIO_PIN_13,GPIO_PIN_SET);HAL_Delay(2);
    HAL_GPIO_TogglePin(GPIOC,GPIO_PIN_13);HAL_Delay(2);
    HAL_GPIO_WritePin(GPIOC,GPIO_PIN_13,GPIO_PIN_SET);HAL_Delay(1);
    HAL_GPIO_WritePin(GPIOC,GPIO_PIN_13,GPIO_PIN_RESET);
    RESULT[11]=HAL_GetTick();RESULT[12]=0x5a;
    for(;;)__WFI();
}
