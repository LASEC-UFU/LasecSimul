#include "blink.h"
#include "../../guest_stm32_selftest/src/stm32f405.h"

/* O SysTick do nucleo a 1 kHz, com o HSI de 16 MHz do reset */
#define SYST_CSR REG(0xE000E010u)
#define SYST_RVR REG(0xE000E014u)
#define SYST_CVR REG(0xE000E018u)

static volatile uint32_t ticks;
void SysTick_Handler(void) { ticks++; }

void pinMode(uint32_t pin)
{
    RCC_AHB1ENR |= RCC_AHB1ENR_GPIOBEN;
    REG(0x40020400u) = (REG(0x40020400u) & ~(3u << (2 * pin))) | 1u << (2 * pin); /* GPIOB_MODER: saida */
    SYST_RVR = 16000u - 1u;
    SYST_CVR = 0;
    SYST_CSR = 7;
}

void digitalWrite(uint32_t pin, int level) { REG(0x40020418u) = 1u << (level ? pin : pin + 16); /* GPIOB_BSRR */ }

void delay(uint32_t ms)
{
    const uint32_t start = ticks;
    while (ticks - start < ms) __asm volatile("wfi");
}
