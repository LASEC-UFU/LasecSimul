/* A placa do autoteste e das medicoes: relogios (HSI, PLL a 168 MHz, SysTick de 1 ms, o LED em PC12), a USART1 em PA9/PA10
 * a 115200 com a recepcao por interrupcao, e as interrupcoes pelos vetores na RAM. */
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "selftest.h"

uint32_t hclk = 16000000u, pclk1 = 16000000u, pclk2 = 16000000u; /* depois do reset: o HSI */
volatile uint32_t ms;
volatile bool blink;

/* ------------------------------------------------------------------ a USART1, com a recepcao por interrupcao */

static volatile uint8_t rx_queue[64];
static volatile uint32_t rx_head, rx_errors;
static uint32_t rx_tail;

int console_getc(void)
{
    return rx_tail == rx_head ? -1 : rx_queue[rx_tail++ % sizeof rx_queue];
}
uint32_t console_errors(void)
{
    const uint32_t errors = rx_errors;
    rx_errors = 0;
    return errors;
}

void USART1_IRQHandler(void)
{
    const uint32_t status = USART_SR(USART1_BASE), data = USART_DR(USART1_BASE);
    if (status & USART_SR_RXNE) rx_queue[rx_head++ % sizeof rx_queue] = (uint8_t)data;
    if (status & (USART_SR_ORE | USART_SR_FE | USART_SR_NF | USART_SR_PE)) rx_errors++;
}

void put(const char *text)
{
    for (; *text; text++) {
        while (!(USART_SR(USART1_BASE) & USART_SR_TXE)) {}
        USART_DR(USART1_BASE) = (uint8_t)*text;
    }
}

void say(const char *format, ...)
{
    char line[160];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof line, format, args);
    va_end(args);
    put(line);
    put("\r\n");
}

void report(const char *name, bool ok, const char *format, ...)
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

void console_init(void)
{
    RCC_AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    RCC_APB2ENR |= RCC_APB2ENR_USART1EN;
    GPIO_AFRH(PORT_A) = (GPIO_AFRH(PORT_A) & ~(0xFFu << 4)) | (0x77u << 4); /* AF7: USART1 em PA9 e PA10 */
    pin_mode(PORT_A, 9, MODE_AF);
    pin_mode(PORT_A, 10, MODE_AF);
    while (!(USART_SR(USART1_BASE) & USART_SR_TC)) {}
    USART_BRR(USART1_BASE) = (pclk2 + 115200u / 2) / 115200u;
    USART_CR1(USART1_BASE) = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE;
    NVIC_ISER(37 / 32) = 1u << (37 % 32);
}

/* ------------------------------------------------------------------ relogios */

void SysTick_Handler(void)
{
    ms++;
    if (blink) GPIO_BSRR(PORT_C) = (GPIO_ODR(PORT_C) & (1u << 12)) ? 1u << (12 + 16) : 1u << 12; /* 1 kHz: 500 Hz de onda */
}

void tick_init(void)
{
    SYST_RVR = hclk / 1000u - 1u;
    SYST_CVR = 0;
    SYST_CSR = 7u;
}

void delay_ms(uint32_t count)
{
    const uint32_t start = ms;
    while (ms - start < count) __asm__ volatile("wfi");
}
void delay_us(uint32_t count)
{
    const uint32_t start = cycles_now(), cycles = count * (hclk / 1000000u);
    while (cycles_now() - start < cycles) {}
}

/* ------------------------------------------------------------------ interrupcoes: os vetores na RAM, pelo VTOR */

extern void (*const vectors[16 + 82])(void);
__attribute__((aligned(512))) static void (*ram_vectors[16 + 82])(void);

void exception_on(int number, void (*handler)(void))
{
    if (SCB_VTOR != (uint32_t)ram_vectors) {
        memcpy(ram_vectors, vectors, sizeof ram_vectors);
        SCB_VTOR = (uint32_t)ram_vectors;
    }
    ram_vectors[number] = handler;
    __asm__ volatile("dsb");
}
void irq_on(int irq, void (*handler)(void))
{
    exception_on(16 + irq, handler);
    NVIC_ISER(irq / 32) = 1u << (irq % 32);
}
void irq_off(int irq)
{
    NVIC_ICER(irq / 32) = 1u << (irq % 32);
    NVIC_ICPR(irq / 32) = 1u << (irq % 32);
}

void pin_af(int port, int pin, uint32_t af)
{
    volatile uint32_t *const afr = &REG(GPIO_BASE(port) + 0x20u + 4u * (pin / 8));
    *afr = (*afr & ~(15u << (4 * (pin % 8)))) | (af << (4 * (pin % 8)));
    pin_mode(port, pin, MODE_AF);
}

/* HSE de 8 MHz, PLL para 168 MHz (M 8, N 336, P 2, Q 7), flash com 5 ciclos de espera, escala 1 de tensao, APB1 a 42 MHz e
 * APB2 a 84 MHz: o que o SystemClock_Config do CubeMX faz. O PLLON vai pelo bit-band, como no HAL. */
const char *clock_168mhz(void)
{
    RCC_CR |= RCC_CR_HSEON;
    if (!WAIT(RCC_CR & RCC_CR_HSERDY, 100000)) return "o HSE nao ficou pronto";
    RCC_APB1ENR |= RCC_APB1ENR_PWREN;
    PWR_CR |= PWR_CR_VOS;
    FLASH_ACR = FLASH_ACR_ICEN | FLASH_ACR_DCEN | FLASH_ACR_PRFTEN | 5u;
    if ((FLASH_ACR & FLASH_ACR_LATENCY_MASK) != 5u) return "o FLASH_ACR nao guardou a latencia";
    RCC_PLLCFGR = 8u | (336u << 6) | (0u << 16) | RCC_PLLCFGR_SRC_HSE | (7u << 24);
    BITBAND_PERIPH(RCC_BASE, 24) = 1;
    if (!WAIT(RCC_CR & RCC_CR_PLLRDY, 100000)) return "o PLL nao ficou pronto";
    if (!WAIT(PWR_CSR & PWR_CSR_VOSRDY, 100000)) return "o VOSRDY nao subiu";
    RCC_CFGR = (5u << 10) | (4u << 13) | RCC_CFGR_SW_PLL; /* HCLK /1, APB1 /4, APB2 /2 */
    if (!WAIT((RCC_CFGR & RCC_CFGR_SWS_MASK) == RCC_CFGR_SWS_PLL, 100000)) return "o PLL nao virou o relogio do sistema";
    hclk = 168000000u;
    pclk1 = 42000000u;
    pclk2 = 84000000u;
    return 0;
}
