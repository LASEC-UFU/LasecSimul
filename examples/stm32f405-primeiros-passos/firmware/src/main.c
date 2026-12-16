/* STM32F405: primeiros passos (examples/stm32f405-primeiros-passos). Um botao liga e desliga; ligado, o LED verde acende,
 * o amarelo brilha conforme o potenciometro e a USART1 mostra a tensao dele a cada meio segundo.
 *
 * PB0: LED verde. PA8: LED amarelo, pelo PWM do TIM1 (canal 1, 1 kHz). PC13: botao ao GND, com o pull-up do chip. PC3: cursor
 * do potenciometro (ADC1, canal 13). PA9/PA10: USART1 a 115200. Escrito com o STM32Cube/HAL do STM32CubeF4 v1.29.0. */
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "stm32f4xx_hal.h"

UART_HandleTypeDef serial;
TIM_HandleTypeDef pwm;
ADC_HandleTypeDef adc;
static volatile bool on, changed;

static void print(const char *text) { HAL_UART_Transmit(&serial, (const uint8_t *)text, (uint16_t)strlen(text), 100); }

/* HSE de 8 MHz e PLL a 168 MHz, como o CubeMX gera */
static void clock_config(void)
{
    RCC_OscInitTypeDef osc = {.OscillatorType = RCC_OSCILLATORTYPE_HSE, .HSEState = RCC_HSE_ON,
                              .PLL = {.PLLState = RCC_PLL_ON, .PLLSource = RCC_PLLSOURCE_HSE, .PLLM = 8, .PLLN = 336, .PLLP = RCC_PLLP_DIV2, .PLLQ = 7}};
    RCC_ClkInitTypeDef clk = {.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2,
                              .SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK, .AHBCLKDivider = RCC_SYSCLK_DIV1,
                              .APB1CLKDivider = RCC_HCLK_DIV4, .APB2CLKDivider = RCC_HCLK_DIV2};
    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);
    HAL_RCC_OscConfig(&osc);
    HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_5);
}

static void pins_init(void)
{
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    GPIO_InitTypeDef pin = {.Pin = GPIO_PIN_0, .Mode = GPIO_MODE_OUTPUT_PP, .Pull = GPIO_NOPULL, .Speed = GPIO_SPEED_FREQ_LOW};
    HAL_GPIO_Init(GPIOB, &pin); /* LED verde */
    pin = (GPIO_InitTypeDef){.Pin = GPIO_PIN_13, .Mode = GPIO_MODE_IT_FALLING, .Pull = GPIO_PULLUP};
    HAL_GPIO_Init(GPIOC, &pin); /* botao */
    HAL_NVIC_SetPriority(EXTI15_10_IRQn, 2, 0);
    HAL_NVIC_EnableIRQ(EXTI15_10_IRQn);
    pin = (GPIO_InitTypeDef){.Pin = GPIO_PIN_3, .Mode = GPIO_MODE_ANALOG, .Pull = GPIO_NOPULL};
    HAL_GPIO_Init(GPIOC, &pin); /* potenciometro */
    pin = (GPIO_InitTypeDef){.Pin = GPIO_PIN_9 | GPIO_PIN_10, .Mode = GPIO_MODE_AF_PP, .Pull = GPIO_PULLUP,
                             .Speed = GPIO_SPEED_FREQ_VERY_HIGH, .Alternate = GPIO_AF7_USART1};
    HAL_GPIO_Init(GPIOA, &pin); /* USART1 */
    pin = (GPIO_InitTypeDef){.Pin = GPIO_PIN_8, .Mode = GPIO_MODE_AF_PP, .Pull = GPIO_NOPULL,
                             .Speed = GPIO_SPEED_FREQ_LOW, .Alternate = GPIO_AF1_TIM1};
    HAL_GPIO_Init(GPIOA, &pin); /* LED amarelo */
}

static void serial_init(void)
{
    __HAL_RCC_USART1_CLK_ENABLE();
    serial.Instance = USART1;
    serial.Init = (UART_InitTypeDef){.BaudRate = 115200, .WordLength = UART_WORDLENGTH_8B, .StopBits = UART_STOPBITS_1,
                                     .Parity = UART_PARITY_NONE, .Mode = UART_MODE_TX_RX, .HwFlowCtl = UART_HWCONTROL_NONE,
                                     .OverSampling = UART_OVERSAMPLING_16};
    HAL_UART_Init(&serial);
}

/* TIM1 a 1 kHz: 168 MHz / 168 = 1 MHz, 1000 contagens por periodo */
static void pwm_init(void)
{
    __HAL_RCC_TIM1_CLK_ENABLE();
    pwm.Instance = TIM1;
    pwm.Init = (TIM_Base_InitTypeDef){.Prescaler = 167, .CounterMode = TIM_COUNTERMODE_UP, .Period = 999,
                                      .ClockDivision = TIM_CLOCKDIVISION_DIV1};
    HAL_TIM_PWM_Init(&pwm);
    TIM_OC_InitTypeDef channel = {.OCMode = TIM_OCMODE_PWM1, .Pulse = 0, .OCPolarity = TIM_OCPOLARITY_HIGH, .OCFastMode = TIM_OCFAST_DISABLE};
    HAL_TIM_PWM_ConfigChannel(&pwm, &channel, TIM_CHANNEL_1);
    HAL_TIM_PWM_Start(&pwm, TIM_CHANNEL_1);
}

static void adc_init(void)
{
    __HAL_RCC_ADC1_CLK_ENABLE();
    adc.Instance = ADC1;
    adc.Init = (ADC_InitTypeDef){.ClockPrescaler = ADC_CLOCK_SYNC_PCLK_DIV4, .Resolution = ADC_RESOLUTION_12B,
                                 .DataAlign = ADC_DATAALIGN_RIGHT, .NbrOfConversion = 1, .ExternalTrigConv = ADC_SOFTWARE_START,
                                 .EOCSelection = ADC_EOC_SINGLE_CONV};
    HAL_ADC_Init(&adc);
    ADC_ChannelConfTypeDef channel = {.Channel = ADC_CHANNEL_13, .Rank = 1, .SamplingTime = ADC_SAMPLETIME_84CYCLES};
    HAL_ADC_ConfigChannel(&adc, &channel);
}

static uint32_t read_pot(void)
{
    HAL_ADC_Start(&adc);
    HAL_ADC_PollForConversion(&adc, 10);
    const uint32_t value = HAL_ADC_GetValue(&adc);
    HAL_ADC_Stop(&adc);
    return value;
}

void HAL_GPIO_EXTI_Callback(uint16_t pin)
{
    static uint32_t last = (uint32_t)-50; /* o primeiro clique vale, mesmo logo depois do boot */
    if (pin == GPIO_PIN_13 && HAL_GetTick() - last >= 50) { /* 50 ms contra o repique */
        last = HAL_GetTick();
        on = !on;
        changed = true;
    }
}

int main(void)
{
    HAL_Init();
    clock_config();
    pins_init();
    serial_init();
    pwm_init();
    adc_init();
    char line[64];
    snprintf(line, sizeof line, "STM32F405 a %lu MHz\r\n", HAL_RCC_GetSysClockFreq() / 1000000u);
    print(line);
    print("Aperte o botao e gire o potenciometro.\r\n");

    uint32_t next = HAL_GetTick();
    for (;;) {
        if (changed) {
            changed = false;
            HAL_GPIO_WritePin(GPIOB, GPIO_PIN_0, on ? GPIO_PIN_SET : GPIO_PIN_RESET);
            print(on ? "Ligado\r\n" : "Desligado\r\n");
        }
        const uint32_t value = read_pot();
        __HAL_TIM_SET_COMPARE(&pwm, TIM_CHANNEL_1, on ? value * 1000u / 4095u : 0u);
        if (on && (int32_t)(HAL_GetTick() - next) >= 0) {
            next += 500;
            snprintf(line, sizeof line, "Potenciometro: %lu mV\r\n", value * 3300u / 4095u);
            print(line);
        }
        HAL_Delay(10);
    }
}
