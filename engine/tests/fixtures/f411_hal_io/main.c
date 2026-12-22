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
static UART_HandleTypeDef uart;
static TIM_HandleTypeDef timer;
static uint8_t rx[8];
static const uint8_t tx[8]={0x55,0xaa,0x00,0xff,0x81,0x7e,0x42,0x24};
void USART2_IRQHandler(void){HAL_UART_IRQHandler(&uart);}
void TIM2_IRQHandler(void){HAL_TIM_IRQHandler(&timer);}
void HAL_UART_RxCpltCallback(UART_HandleTypeDef *h){if(h==&uart){for(unsigned i=0;i<8;++i)RESULT[20+i]=rx[i];RESULT[14]++;}}
void HAL_UART_ErrorCallback(UART_HandleTypeDef *h){if(h==&uart)RESULT[15]=h->ErrorCode;}
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *h){if(h==&timer && ++RESULT[16]==5)RESULT[17]=HAL_TIM_Base_Stop_IT(h);}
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
    __HAL_RCC_GPIOA_CLK_ENABLE();__HAL_RCC_USART2_CLK_ENABLE();__HAL_RCC_TIM2_CLK_ENABLE();
    GPIO_InitTypeDef gpio={0};gpio.Pin=GPIO_PIN_2|GPIO_PIN_3;gpio.Mode=GPIO_MODE_AF_PP;
    gpio.Pull=GPIO_PULLUP;gpio.Speed=GPIO_SPEED_FREQ_HIGH;gpio.Alternate=GPIO_AF7_USART2;HAL_GPIO_Init(GPIOA,&gpio);
    uart.Instance=USART2;uart.Init.BaudRate=1000000;uart.Init.WordLength=UART_WORDLENGTH_8B;
    uart.Init.StopBits=UART_STOPBITS_1;uart.Init.Parity=UART_PARITY_NONE;uart.Init.Mode=UART_MODE_TX_RX;
    uart.Init.HwFlowCtl=UART_HWCONTROL_NONE;uart.Init.OverSampling=UART_OVERSAMPLING_16;
    RESULT[9]=HAL_UART_Init(&uart);
    timer.Instance=TIM2;timer.Init.Prescaler=99;timer.Init.CounterMode=TIM_COUNTERMODE_UP;
    timer.Init.Period=99;timer.Init.ClockDivision=TIM_CLOCKDIVISION_DIV1;timer.Init.AutoReloadPreload=TIM_AUTORELOAD_PRELOAD_DISABLE;
    RESULT[10]=HAL_TIM_Base_Init(&timer);
    HAL_NVIC_SetPriority(USART2_IRQn,1,0);HAL_NVIC_EnableIRQ(USART2_IRQn);
    HAL_NVIC_SetPriority(TIM2_IRQn,2,0);HAL_NVIC_EnableIRQ(TIM2_IRQn);
    RESULT[11]=HAL_TIM_Base_Start_IT(&timer);
    RESULT[12]=HAL_UART_Receive_IT(&uart,rx,sizeof(rx));
    RESULT[13]=HAL_UART_Transmit(&uart,tx,sizeof(tx),10);
    while(RESULT[16]<5)__WFI();
    RESULT[18]=HAL_GetTick();RESULT[19]=0x5a;
    for(;;)__WFI();
}
