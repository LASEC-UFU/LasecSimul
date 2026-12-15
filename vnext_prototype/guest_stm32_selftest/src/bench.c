/* As cargas da medicao de desempenho (docs/79): um binario por carga, no circuito do autoteste (scripts/lib/stm32-board.mjs).
 * Cada um liga o PLL a 168 MHz, diz "[BENCH] <carga>" pela USART1 e fica no regime, sem escrever mais nada.
 *
 *   ocioso  so' o SysTick de 1 ms e o WFI
 *   gpio    o TIM7 vira PB0 a 10 kHz; PB1, no mesmo fio, interrompe pelo EXTI nas duas bordas
 *   uart    a USART2 manda e recebe sem parar a 115200 (PA2-PA3)
 *   pwm     TIM1 a 10 kHz, 25 %, com a saida complementar e tempo morto (PA8, PB13); o processador no WFI
 *   adc     TIM2 a 10 kHz dispara o ADC1 no divisor de PC3, e o DMA2 guarda num buffer circular
 *   spi     o SPI1 mestre transmite sem parar a 5,25 MHz (PA5, PA7)
 *   i2c     o I2C1 le' 16 bytes da memoria de 0x50 sem parar, a 400 kHz (PB8, PB9) */
#include <string.h>
#include "selftest.h"

#define TIM(base, offset) REG((base) + (offset)) /* CR1 0, CR2 4, DIER 0xC, SR 0x10, EGR 0x14, CCMR1 0x18, CCER 0x20, PSC 0x28, ARR 0x2C, CCR1 0x34, BDTR 0x44 */
#define TIM1 0x40010000u
#define TIM2 0x40000000u
#define TIM7 0x40001400u

static void tim7_irq(void)
{
    TIM(TIM7, 0x10) = 0;
    GPIO_BSRR(PORT_B) = (GPIO_ODR(PORT_B) & 1u) ? 1u << 16 : 1u;
}
static volatile uint32_t edges;
static void exti1_irq(void)
{
    EXTI_PR = 2u;
    edges++;
}

static void gpio(void)
{
    RCC_AHB1ENR |= RCC_AHB1ENR_GPIOBEN;
    RCC_APB1ENR |= 1u << 5;
    RCC_APB2ENR |= RCC_APB2ENR_SYSCFGEN;
    pin_mode(PORT_B, 0, MODE_OUT);
    pin_mode(PORT_B, 1, MODE_IN);
    SYSCFG_EXTICR(0) = (SYSCFG_EXTICR(0) & ~0xF0u) | 0x10u;
    EXTI_RTSR |= 2u;
    EXTI_FTSR |= 2u;
    EXTI_IMR |= 2u;
    irq_on(7, exti1_irq);
    TIM(TIM7, 0x28) = 2u * pclk1 / 1000000u - 1u; /* 1 MHz */
    TIM(TIM7, 0x2C) = 49;                          /* 50 us: 10 kHz de onda */
    TIM(TIM7, 0x14) = 1;
    TIM(TIM7, 0x10) = 0;
    TIM(TIM7, 0x0C) = 1;
    irq_on(55, tim7_irq);
    TIM(TIM7, 0x00) = 1;
}

static void uart(void)
{
    RCC_APB1ENR |= RCC_APB1ENR_USART2EN;
    pin_af(PORT_A, 2, 7);
    pin_af(PORT_A, 3, 7);
    USART_BRR(USART2_BASE) = (pclk1 + 115200u / 2) / 115200u;
    USART_CR1(USART2_BASE) = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE;
    for (uint8_t next = 0;;) {
        if (USART_SR(USART2_BASE) & USART_SR_TXE) USART_DR(USART2_BASE) = next++;
        if (USART_SR(USART2_BASE) & USART_SR_RXNE) (void)USART_DR(USART2_BASE);
    }
}

static void pwm(void)
{
    RCC_AHB1ENR |= RCC_AHB1ENR_GPIOBEN;
    RCC_APB2ENR |= 1u;
    pin_af(PORT_A, 8, 1);
    pin_af(PORT_B, 13, 1);
    TIM(TIM1, 0x28) = 0;
    TIM(TIM1, 0x2C) = 16799;
    TIM(TIM1, 0x18) = 0x0068;
    TIM(TIM1, 0x34) = 4200;
    TIM(TIM1, 0x20) = 5;
    TIM(TIM1, 0x14) = 1;
    TIM(TIM1, 0x44) = 100u | (1u << 15);
    TIM(TIM1, 0x00) = 1;
}

static void adc(void)
{
    static uint16_t samples[64];
    RCC_APB2ENR |= 1u << 8;
    RCC_APB1ENR |= 1u;
    RCC_AHB1ENR |= RCC_AHB1ENR_GPIOCEN | 1u << 22;
    pin_mode(PORT_C, 3, MODE_ANALOG);
    REG(0x40012304u) = 1u << 16;       /* ADC_CCR: PCLK2 / 4 */
    REG(0x40012000u + 0x34) = 13;      /* SQR3: canal 13 */
    REG(0x40026400u + 0x10) = 0;       /* DMA2, fluxo 0 */
    REG(0x40026400u + 0x14) = 64;
    REG(0x40026400u + 0x18) = 0x40012000u + 0x4C;
    REG(0x40026400u + 0x1C) = (uint32_t)samples;
    REG(0x40026400u + 0x10) = 1u << 13 | 1u << 11 | 1u << 10 | 1u << 8 | 1u; /* 16 bits, MINC, circular */
    REG(0x40012000u + 0x08) = 1u | 1u << 8 | 1u << 9 | 1u << 28 | 6u << 24;  /* ADON, DMA, DDS, TIM2_TRGO */
    TIM(TIM2, 0x04) = 2u << 4;
    TIM(TIM2, 0x2C) = 2u * pclk1 / 10000u - 1u;
    TIM(TIM2, 0x14) = 1;
    TIM(TIM2, 0x00) = 1;
}

static void spi(void)
{
    RCC_APB2ENR |= 1u << 12;
    pin_af(PORT_A, 5, 5);
    pin_af(PORT_A, 7, 5);
    REG(0x40013000u + 0x00) = 1u << 2 | 1u << 9 | 1u << 8 | 3u << 3; /* MSTR, SSM, SSI, 84 MHz / 16 */
    REG(0x40013000u + 0x00) |= 1u << 6;
    for (uint8_t next = 0;;) {
        if (REG(0x40013000u + 0x08) & 2u) REG(0x40013000u + 0x0C) = next++;
        if (REG(0x40013000u + 0x08) & 1u) (void)REG(0x40013000u + 0x0C);
    }
}

static void i2c(void)
{
    uint8_t data[16];
    i2c_memory_open(1);
    for (;;) i2c_memory_read(0, data, sizeof data);
}

int main(void)
{
    cycles_init();
    clock_168mhz();
    tick_init();
    console_init();
    say("[BENCH] " BENCH_NAME);
    while (!(USART_SR(USART1_BASE) & USART_SR_TC)) {}
    BENCH_START();
    for (;;) __asm__ volatile("wfi");
}
