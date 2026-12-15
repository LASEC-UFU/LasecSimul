/* O STM32F405 pelo STM32Cube/HAL (docs/79): o que um projeto do CubeMX faz, com o HAL v1.8.6 e o CMSIS v2.6.12 (os do
 * STM32CubeF4 v1.29.0). Roda no circuito do teste de placa (scripts/lib/stm32-board.mjs), que confere as linhas "[T]" daqui e,
 * de fora, o mesmo que no autoteste: o LED de 1 ms em PC12, a serial em PA9, o PWM complementar do TIM1 em PA8 e PB13, o eco,
 * o botao em PC13, o Lockup e o NRST. */
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "stm32f4xx_hal.h"

UART_HandleTypeDef console, uart2;
TIM_HandleTypeDef tim1;
ADC_HandleTypeDef adc1;
DMA_HandleTypeDef adc_dma;
SPI_HandleTypeDef spi1, spi2;
I2C_HandleTypeDef i2c1;

#define READY_MAGIC 0x600DF00Du /* em boot_magic: o autoteste ja' passou, e o reset que vier e' de fora */
__attribute__((section(".noinit"))) static uint32_t boot_magic;
volatile bool blink;
static volatile uint32_t presses, exti1_edges, console_errors;
static volatile bool uart2_done, spi2_done, adc_done;
static uint8_t console_byte;
static volatile uint8_t rx_queue[64];
static volatile uint32_t rx_head;
static uint32_t rx_tail;

/* ------------------------------------------------------------------ a USART1 */

static void put(const char *text) { HAL_UART_Transmit(&console, (const uint8_t *)text, (uint16_t)strlen(text), 100); }

static void say(const char *format, ...)
{
    char line[160];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof line, format, args);
    va_end(args);
    put(line);
    put("\r\n");
}

static void report(const char *name, bool ok, const char *format, ...)
{
    char line[160];
    int used = snprintf(line, sizeof line, "[T] %s %s ", name, ok ? "OK" : "FALHOU");
    va_list args;
    va_start(args, format);
    vsnprintf(line + used, sizeof line - used, format, args);
    va_end(args);
    put(line);
    put("\r\n");
}

static void af(GPIO_TypeDef *port, uint32_t pins, uint32_t mode, uint32_t pull, uint32_t alternate)
{
    GPIO_InitTypeDef init = {.Pin = pins, .Mode = mode, .Pull = pull, .Speed = GPIO_SPEED_FREQ_VERY_HIGH, .Alternate = alternate};
    HAL_GPIO_Init(port, &init);
}

static void console_init(void)
{
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_USART1_CLK_ENABLE();
    af(GPIOA, GPIO_PIN_9 | GPIO_PIN_10, GPIO_MODE_AF_PP, GPIO_PULLUP, GPIO_AF7_USART1);
    console.Instance = USART1;
    console.Init = (UART_InitTypeDef){.BaudRate = 115200, .WordLength = UART_WORDLENGTH_8B, .StopBits = UART_STOPBITS_1,
                                      .Parity = UART_PARITY_NONE, .Mode = UART_MODE_TX_RX, .HwFlowCtl = UART_HWCONTROL_NONE,
                                      .OverSampling = UART_OVERSAMPLING_16};
    HAL_UART_Init(&console);
    HAL_NVIC_SetPriority(USART1_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(USART1_IRQn);
    HAL_UART_Receive_IT(&console, &console_byte, 1);
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *uart)
{
    if (uart == &uart2) {
        uart2_done = true;
    } else if (uart == &console) {
        rx_queue[rx_head++ % sizeof rx_queue] = console_byte;
        HAL_UART_Receive_IT(&console, &console_byte, 1);
    }
}
void HAL_UART_ErrorCallback(UART_HandleTypeDef *uart)
{
    if (uart == &console) {
        console_errors++;
        HAL_UART_Receive_IT(&console, &console_byte, 1);
    }
}

/* ------------------------------------------------------------------ relogios: o SystemClock_Config do CubeMX */

static bool system_clock_config(void)
{
    RCC_OscInitTypeDef osc = {0};
    RCC_ClkInitTypeDef clk = {0};
    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);
    osc.OscillatorType = RCC_OSCILLATORTYPE_HSE;
    osc.HSEState = RCC_HSE_ON;
    osc.PLL.PLLState = RCC_PLL_ON;
    osc.PLL.PLLSource = RCC_PLLSOURCE_HSE;
    osc.PLL.PLLM = 8;
    osc.PLL.PLLN = 336;
    osc.PLL.PLLP = RCC_PLLP_DIV2;
    osc.PLL.PLLQ = 7;
    if (HAL_RCC_OscConfig(&osc) != HAL_OK) return false;
    clk.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    clk.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
    clk.AHBCLKDivider = RCC_SYSCLK_DIV1;
    clk.APB1CLKDivider = RCC_HCLK_DIV4;
    clk.APB2CLKDivider = RCC_HCLK_DIV2;
    return HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_5) == HAL_OK;
}

static uint32_t us_since(uint32_t cycles) { return (DWT->CYCCNT - cycles) / (SystemCoreClock / 1000000u); }

static void clock_test(bool configured)
{
    const uint32_t from = DWT->CYCCNT;
    HAL_Delay(10); /* 10 ticks inteiros: entre 10 e 11 ms */
    const uint32_t us = us_since(from);
    const bool clocks = HAL_RCC_GetSysClockFreq() == 168000000u && HAL_RCC_GetPCLK1Freq() == 42000000u &&
                        HAL_RCC_GetPCLK2Freq() == 84000000u;
    report("hal_relogio", configured && clocks && us >= 10000 && us <= 11100, "SYSCLK %lu, APB1 %lu, APB2 %lu, HAL_Delay(10) em %lu us",
           HAL_RCC_GetSysClockFreq(), HAL_RCC_GetPCLK1Freq(), HAL_RCC_GetPCLK2Freq(), us);
}

/* ------------------------------------------------------------------ GPIO e EXTI: PB0-PB1 */

void HAL_GPIO_EXTI_Callback(uint16_t pin)
{
    if (pin == GPIO_PIN_1) exti1_edges++;
    if (pin == GPIO_PIN_13) presses++;
}

static void spin_us(uint32_t us)
{
    const uint32_t from = DWT->CYCCNT;
    while (us_since(from) < us) {}
}

static void gpio_test(void)
{
    __HAL_RCC_GPIOB_CLK_ENABLE();
    af(GPIOB, GPIO_PIN_0, GPIO_MODE_OUTPUT_PP, GPIO_NOPULL, 0);
    af(GPIOB, GPIO_PIN_1, GPIO_MODE_IT_RISING, GPIO_NOPULL, 0);
    HAL_NVIC_SetPriority(EXTI1_IRQn, 2, 0);
    HAL_NVIC_EnableIRQ(EXTI1_IRQn);
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_0, GPIO_PIN_SET);
    const bool high = HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_1) == GPIO_PIN_SET;
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_0, GPIO_PIN_RESET);
    const bool low = HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_1) == GPIO_PIN_RESET;
    report("hal_gpio", high && low, "alto=%d baixo=%d", high, low);

    exti1_edges = 0;
    for (int i = 0; i < 10; i++) {
        HAL_GPIO_TogglePin(GPIOB, GPIO_PIN_0);
        spin_us(5);
        HAL_GPIO_TogglePin(GPIOB, GPIO_PIN_0);
        spin_us(5);
    }
    report("hal_exti", exti1_edges == 10, "%lu subidas de 10", exti1_edges);
    HAL_NVIC_DisableIRQ(EXTI1_IRQn);
}

/* ------------------------------------------------------------------ a USART2 com o TX no RX (PA2-PA3), por interrupcao */

static void uart_test(void)
{
    __HAL_RCC_USART2_CLK_ENABLE();
    af(GPIOA, GPIO_PIN_2 | GPIO_PIN_3, GPIO_MODE_AF_PP, GPIO_PULLUP, GPIO_AF7_USART2);
    uart2.Instance = USART2;
    uart2.Init = console.Init;
    HAL_UART_Init(&uart2);
    HAL_NVIC_SetPriority(USART2_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(USART2_IRQn);
    uint8_t out[16], in[16] = {0};
    for (unsigned i = 0; i < sizeof out; i++) out[i] = (uint8_t)(0x30 + i * 7);
    uart2_done = false;
    HAL_UART_Receive_IT(&uart2, in, sizeof in);
    const uint32_t from = DWT->CYCCNT;
    HAL_UART_Transmit(&uart2, out, sizeof out, 100);
    const uint32_t start = HAL_GetTick();
    while (!uart2_done && HAL_GetTick() - start < 50) {}
    const uint32_t us = us_since(from);
    report("hal_uart", uart2_done && !memcmp(in, out, sizeof out) && us >= 1388 && us <= 1600, "%s, %lu us (16 bytes a 115200: 1389)",
           uart2_done ? (memcmp(in, out, sizeof out) ? "errados" : "certos") : "nao chegaram", us);
}

/* ------------------------------------------------------------------ o ADC1 no divisor de PC3: uma conversao, e 16 pelo DMA */

void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *adc)
{
    (void)adc;
    adc_done = true;
}

static void adc_init(bool continuous)
{
    adc1.Instance = ADC1;
    adc1.Init = (ADC_InitTypeDef){.ClockPrescaler = ADC_CLOCK_SYNC_PCLK_DIV4, .Resolution = ADC_RESOLUTION_12B, .ScanConvMode = DISABLE,
                                  .ContinuousConvMode = continuous ? ENABLE : DISABLE, .DiscontinuousConvMode = DISABLE,
                                  .ExternalTrigConvEdge = ADC_EXTERNALTRIGCONVEDGE_NONE, .ExternalTrigConv = ADC_SOFTWARE_START,
                                  .DataAlign = ADC_DATAALIGN_RIGHT, .NbrOfConversion = 1, .DMAContinuousRequests = DISABLE,
                                  .EOCSelection = ADC_EOC_SINGLE_CONV};
    HAL_ADC_Init(&adc1);
    ADC_ChannelConfTypeDef channel = {.Channel = ADC_CHANNEL_13, .Rank = 1, .SamplingTime = ADC_SAMPLETIME_84CYCLES};
    HAL_ADC_ConfigChannel(&adc1, &channel);
}

static void adc_test(void)
{
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_ADC1_CLK_ENABLE();
    __HAL_RCC_DMA2_CLK_ENABLE();
    af(GPIOC, GPIO_PIN_3, GPIO_MODE_ANALOG, GPIO_NOPULL, 0);
    adc_init(false);
    HAL_ADC_Start(&adc1);
    const bool converted = HAL_ADC_PollForConversion(&adc1, 10) == HAL_OK;
    const uint32_t value = HAL_ADC_GetValue(&adc1);
    HAL_ADC_Stop(&adc1);
    report("hal_adc", converted && value >= 2040 && value <= 2055, "divisor %lu (2047)", value);

    adc_dma.Instance = DMA2_Stream0;
    adc_dma.Init = (DMA_InitTypeDef){.Channel = DMA_CHANNEL_0, .Direction = DMA_PERIPH_TO_MEMORY, .PeriphInc = DMA_PINC_DISABLE,
                                     .MemInc = DMA_MINC_ENABLE, .PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD,
                                     .MemDataAlignment = DMA_MDATAALIGN_HALFWORD, .Mode = DMA_NORMAL, .Priority = DMA_PRIORITY_LOW,
                                     .FIFOMode = DMA_FIFOMODE_DISABLE};
    HAL_DMA_Init(&adc_dma);
    __HAL_LINKDMA(&adc1, DMA_Handle, adc_dma);
    HAL_NVIC_SetPriority(DMA2_Stream0_IRQn, 2, 0);
    HAL_NVIC_EnableIRQ(DMA2_Stream0_IRQn);
    adc_init(true);
    static uint16_t samples[16];
    adc_done = false;
    HAL_ADC_Start_DMA(&adc1, (uint32_t *)samples, 16);
    const uint32_t start = HAL_GetTick();
    while (!adc_done && HAL_GetTick() - start < 20) {}
    HAL_ADC_Stop_DMA(&adc1);
    uint32_t wrong = 0;
    for (int i = 0; i < 16; i++) wrong += samples[i] < 2040 || samples[i] > 2055;
    report("hal_adc_dma", adc_done && !wrong, "16 amostras pelo DMA2, %lu fora de 2047", wrong);
}

/* ------------------------------------------------------------------ SPI1 mestre e SPI2 escravo pelos fios */

void HAL_SPI_TxRxCpltCallback(SPI_HandleTypeDef *spi)
{
    if (spi == &spi2) spi2_done = true;
}

static void spi_test(void)
{
    __HAL_RCC_SPI1_CLK_ENABLE();
    __HAL_RCC_SPI2_CLK_ENABLE();
    af(GPIOA, GPIO_PIN_5 | GPIO_PIN_7, GPIO_MODE_AF_PP, GPIO_NOPULL, GPIO_AF5_SPI1);
    af(GPIOB, GPIO_PIN_4, GPIO_MODE_AF_PP, GPIO_NOPULL, GPIO_AF5_SPI1);
    af(GPIOB, GPIO_PIN_10 | GPIO_PIN_12 | GPIO_PIN_14 | GPIO_PIN_15, GPIO_MODE_AF_PP, GPIO_NOPULL, GPIO_AF5_SPI2);
    af(GPIOA, GPIO_PIN_4, GPIO_MODE_OUTPUT_PP, GPIO_NOPULL, 0); /* o NSS do mestre, por programa */
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_4, GPIO_PIN_SET);
    const SPI_InitTypeDef common = {.Direction = SPI_DIRECTION_2LINES, .DataSize = SPI_DATASIZE_8BIT, .CLKPolarity = SPI_POLARITY_LOW,
                                    .CLKPhase = SPI_PHASE_1EDGE, .BaudRatePrescaler = SPI_BAUDRATEPRESCALER_64, .FirstBit = SPI_FIRSTBIT_MSB,
                                    .TIMode = SPI_TIMODE_DISABLE, .CRCCalculation = SPI_CRCCALCULATION_DISABLE, .CRCPolynomial = 7};
    spi2.Instance = SPI2;
    spi2.Init = common;
    spi2.Init.Mode = SPI_MODE_SLAVE;
    spi2.Init.NSS = SPI_NSS_HARD_INPUT;
    spi1.Instance = SPI1;
    spi1.Init = common;
    spi1.Init.Mode = SPI_MODE_MASTER;
    spi1.Init.NSS = SPI_NSS_SOFT;
    HAL_SPI_Init(&spi2);
    HAL_SPI_Init(&spi1);
    HAL_NVIC_SetPriority(SPI2_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(SPI2_IRQn);
    uint8_t master_out[8], master_in[8] = {0}, slave_out[8], slave_in[8] = {0};
    for (int i = 0; i < 8; i++) master_out[i] = (uint8_t)(0xA1 + 3 * i), slave_out[i] = (uint8_t)(0x5C - 5 * i);
    spi2_done = false;
    HAL_SPI_TransmitReceive_IT(&spi2, slave_out, slave_in, 8);
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_4, GPIO_PIN_RESET);
    const bool sent = HAL_SPI_TransmitReceive(&spi1, master_out, master_in, 8, 100) == HAL_OK;
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_4, GPIO_PIN_SET);
    const uint32_t start = HAL_GetTick();
    while (!spi2_done && HAL_GetTick() - start < 10) {}
    const bool to_slave = !memcmp(slave_in, master_out, 8), to_master = !memcmp(master_in, slave_out, 8);
    report("hal_spi", sent && spi2_done && to_slave && to_master, "mestre=%d escravo=%d, ao escravo %s, ao mestre %s", sent, spi2_done,
           to_slave ? "certo" : "errado", to_master ? "certo" : "errado");
}

/* ------------------------------------------------------------------ a memoria de 0x50 no I2C1 (PB8, PB9), a 400 kHz */

static void i2c_test(void)
{
    __HAL_RCC_I2C1_CLK_ENABLE();
    af(GPIOB, GPIO_PIN_8 | GPIO_PIN_9, GPIO_MODE_AF_OD, GPIO_NOPULL, GPIO_AF4_I2C1);
    i2c1.Instance = I2C1;
    i2c1.Init = (I2C_InitTypeDef){.ClockSpeed = 400000, .DutyCycle = I2C_DUTYCYCLE_2, .OwnAddress1 = 0, .AddressingMode = I2C_ADDRESSINGMODE_7BIT,
                                  .DualAddressMode = I2C_DUALADDRESS_DISABLE, .GeneralCallMode = I2C_GENERALCALL_DISABLE,
                                  .NoStretchMode = I2C_NOSTRETCH_DISABLE};
    HAL_I2C_Init(&i2c1);
    const bool there = HAL_I2C_IsDeviceReady(&i2c1, 0x50 << 1, 2, 10) == HAL_OK;
    const bool absent = HAL_I2C_IsDeviceReady(&i2c1, 0x23 << 1, 1, 10) != HAL_OK;
    uint8_t out[8], in[8] = {0};
    for (int i = 0; i < 8; i++) out[i] = (uint8_t)(0x11 * (i + 1));
    const bool written = HAL_I2C_Mem_Write(&i2c1, 0x50 << 1, 0x40, I2C_MEMADD_SIZE_8BIT, out, 8, 100) == HAL_OK;
    const bool read = HAL_I2C_Mem_Read(&i2c1, 0x50 << 1, 0x40, I2C_MEMADD_SIZE_8BIT, in, 8, 100) == HAL_OK;
    report("hal_i2c", there && absent && written && read && !memcmp(in, out, 8), "presente=%d ausente=%d escrita=%d leitura=%d, %s", there,
           absent, written, read, memcmp(in, out, 8) ? "diferente" : "igual");
}

/* ------------------------------------------------------------------ TIM1: 10 kHz, 25 %, CH1 e CH1N com tempo morto */

static void pwm_start(void)
{
    __HAL_RCC_TIM1_CLK_ENABLE();
    af(GPIOA, GPIO_PIN_8, GPIO_MODE_AF_PP, GPIO_NOPULL, GPIO_AF1_TIM1);
    af(GPIOB, GPIO_PIN_13, GPIO_MODE_AF_PP, GPIO_NOPULL, GPIO_AF1_TIM1);
    tim1.Instance = TIM1;
    tim1.Init = (TIM_Base_InitTypeDef){.Prescaler = 0, .CounterMode = TIM_COUNTERMODE_UP, .Period = 16799,
                                       .ClockDivision = TIM_CLOCKDIVISION_DIV1, .RepetitionCounter = 0,
                                       .AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE};
    bool ok = HAL_TIM_PWM_Init(&tim1) == HAL_OK;
    TIM_OC_InitTypeDef channel = {.OCMode = TIM_OCMODE_PWM1, .Pulse = 4200, .OCPolarity = TIM_OCPOLARITY_HIGH,
                                  .OCNPolarity = TIM_OCNPOLARITY_HIGH, .OCFastMode = TIM_OCFAST_DISABLE,
                                  .OCIdleState = TIM_OCIDLESTATE_RESET, .OCNIdleState = TIM_OCNIDLESTATE_RESET};
    ok = ok && HAL_TIM_PWM_ConfigChannel(&tim1, &channel, TIM_CHANNEL_1) == HAL_OK;
    TIM_BreakDeadTimeConfigTypeDef dead = {.OffStateRunMode = TIM_OSSR_DISABLE, .OffStateIDLEMode = TIM_OSSI_DISABLE,
                                           .LockLevel = TIM_LOCKLEVEL_OFF, .DeadTime = 100, .BreakState = TIM_BREAK_DISABLE,
                                           .BreakPolarity = TIM_BREAKPOLARITY_HIGH, .AutomaticOutput = TIM_AUTOMATICOUTPUT_DISABLE};
    ok = ok && HAL_TIMEx_ConfigBreakDeadTime(&tim1, &dead) == HAL_OK;
    ok = ok && HAL_TIM_PWM_Start(&tim1, TIM_CHANNEL_1) == HAL_OK && HAL_TIMEx_PWMN_Start(&tim1, TIM_CHANNEL_1) == HAL_OK;
    report("hal_pwm", ok, "10 kHz, 25 %%, tempo morto de 100 ciclos: o script mede no pino");
}

/* ------------------------------------------------------------------ depois dos testes */

__attribute__((noreturn)) static void ready_loop(void)
{
    __HAL_RCC_GPIOC_CLK_ENABLE();
    af(GPIOC, GPIO_PIN_12, GPIO_MODE_OUTPUT_PP, GPIO_NOPULL, 0);
    af(GPIOC, GPIO_PIN_13, GPIO_MODE_IT_FALLING, GPIO_PULLUP, 0);
    HAL_NVIC_SetPriority(EXTI15_10_IRQn, 2, 0);
    HAL_NVIC_EnableIRQ(EXTI15_10_IRQn);
    blink = true;
    boot_magic = READY_MAGIC;
    say("[PRONTO]");
    uint32_t told = 0;
    for (;;) {
        __WFI();
        if (presses != told) {
            told = presses;
            say("[BOTAO] %lu", told);
        }
        if (console_errors) {
            say("[SERIAL] %lu erros", console_errors);
            console_errors = 0;
        }
        while (rx_tail != rx_head) {
            char echo[2] = {(char)rx_queue[rx_tail++ % sizeof rx_queue], 0};
            if (echo[0] == '!') {
                say("[TRAVANDO]");
                __disable_fault_irq(); /* com FAULTMASK a falha nao tem para onde subir: Lockup */
                __asm__ volatile("udf #0");
            }
            if (echo[0] >= 'a' && echo[0] <= 'z') echo[0] -= 32;
            put(echo);
        }
    }
}

int main(void)
{
    const uint32_t flags = RCC->CSR;
    HAL_Init();
    const bool configured = system_clock_config();
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    console_init();
    __HAL_RCC_CLEAR_RESET_FLAGS();
    if (boot_magic == READY_MAGIC) {
        say("[NRST] RCC_CSR=%08lx, a SRAM %s", flags, flags == RCC_CSR_PINRSTF ? "ficou" : "ficou, mas a causa esta' errada");
        ready_loop();
    }
    say("[INICIO] STM32F405 pelo STM32Cube/HAL %lu.%lu.%lu", HAL_GetHalVersion() >> 24, (HAL_GetHalVersion() >> 16) & 0xFF,
        (HAL_GetHalVersion() >> 8) & 0xFF);
    clock_test(configured);
    gpio_test();
    uart_test();
    adc_test();
    spi_test();
    i2c_test();
    pwm_start();
    ready_loop();
}
