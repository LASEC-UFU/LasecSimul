/* Registradores do STM32F405 usados pelo autoteste (manual RM0090). So' o necessario, sem a biblioteca do fabricante:
 * o teste depende do chip, nao de uma versao do HAL. */
#pragma once
#include <stdint.h>

#define REG(address) (*(volatile uint32_t *)(address))

#define RCC_BASE 0x40023800u
#define RCC_CR REG(RCC_BASE + 0x00)
#define RCC_PLLCFGR REG(RCC_BASE + 0x04)
#define RCC_CFGR REG(RCC_BASE + 0x08)
#define RCC_AHB1RSTR REG(RCC_BASE + 0x10)
#define RCC_APB1RSTR REG(RCC_BASE + 0x20)
#define RCC_APB2RSTR REG(RCC_BASE + 0x24)
#define RCC_AHB1ENR REG(RCC_BASE + 0x30)
#define RCC_APB1ENR REG(RCC_BASE + 0x40)
#define RCC_APB2ENR REG(RCC_BASE + 0x44)
#define RCC_BDCR REG(RCC_BASE + 0x70)
#define RCC_CSR REG(RCC_BASE + 0x74)
#define RCC_CSR_RMVF (1u << 24)
#define RCC_CSR_PINRSTF (1u << 26)
#define RCC_CSR_SFTRSTF (1u << 28)
#define RCC_CR_HSION (1u << 0)
#define RCC_CR_HSIRDY (1u << 1)
#define RCC_CR_HSEON (1u << 16)
#define RCC_CR_HSERDY (1u << 17)
#define RCC_CR_PLLON (1u << 24)
#define RCC_CR_PLLRDY (1u << 25)
#define RCC_PLLCFGR_SRC_HSE (1u << 22)
#define RCC_CFGR_SW_PLL 2u
#define RCC_CFGR_SWS_MASK (3u << 2)
#define RCC_CFGR_SWS_PLL (2u << 2)
#define RCC_AHB1ENR_GPIOAEN (1u << 0)
#define RCC_AHB1ENR_GPIOBEN (1u << 1)
#define RCC_AHB1ENR_GPIOCEN (1u << 2)
#define RCC_APB1ENR_USART2EN (1u << 17)
#define RCC_APB1ENR_PWREN (1u << 28)
#define RCC_APB2ENR_USART1EN (1u << 4)
#define RCC_APB2ENR_SYSCFGEN (1u << 14)

#define FLASH_ACR REG(0x40023C00u)
#define FLASH_ACR_LATENCY_MASK 7u
#define FLASH_ACR_PRFTEN (1u << 8)
#define FLASH_ACR_ICEN (1u << 9)
#define FLASH_ACR_DCEN (1u << 10)

#define PWR_CR REG(0x40007000u)
#define PWR_CSR REG(0x40007004u)
#define PWR_CR_VOS (1u << 14)
#define PWR_CSR_VOSRDY (1u << 14)

#define GPIO_BASE(port) (0x40020000u + 0x400u * (port))
#define GPIO_MODER(port) REG(GPIO_BASE(port) + 0x00)
#define GPIO_OTYPER(port) REG(GPIO_BASE(port) + 0x04)
#define GPIO_PUPDR(port) REG(GPIO_BASE(port) + 0x0C)
#define GPIO_IDR(port) REG(GPIO_BASE(port) + 0x10)
#define GPIO_ODR(port) REG(GPIO_BASE(port) + 0x14)
#define GPIO_BSRR(port) REG(GPIO_BASE(port) + 0x18)
#define GPIO_LCKR(port) REG(GPIO_BASE(port) + 0x1C)
#define GPIO_AFRL(port) REG(GPIO_BASE(port) + 0x20)
#define GPIO_AFRH(port) REG(GPIO_BASE(port) + 0x24)
enum { PORT_A, PORT_B, PORT_C, PORT_D, PORT_E, PORT_F, PORT_G, PORT_H };

enum { MODE_IN, MODE_OUT, MODE_AF, MODE_ANALOG };
enum { PULL_NONE, PULL_UP, PULL_DOWN };
static inline void pin_mode(int port, int pin, uint32_t mode)
{
    GPIO_MODER(port) = (GPIO_MODER(port) & ~(3u << (2 * pin))) | (mode << (2 * pin));
}
static inline void pull(int port, int pin, uint32_t kind)
{
    GPIO_PUPDR(port) = (GPIO_PUPDR(port) & ~(3u << (2 * pin))) | (kind << (2 * pin));
}

#define SYSCFG_EXTICR(n) REG(0x40013808u + 4u * (n))
#define EXTI_IMR REG(0x40013C00u)
#define EXTI_EMR REG(0x40013C04u)
#define EXTI_RTSR REG(0x40013C08u)
#define EXTI_FTSR REG(0x40013C0Cu)
#define EXTI_SWIER REG(0x40013C10u)
#define EXTI_PR REG(0x40013C14u)

#define USART1_BASE 0x40011000u
#define USART2_BASE 0x40004400u
#define USART_SR(base) REG((base) + 0x00)
#define USART_DR(base) REG((base) + 0x04)
#define USART_BRR(base) REG((base) + 0x08)
#define USART_CR1(base) REG((base) + 0x0C)
#define USART_CR2(base) REG((base) + 0x10)
#define USART_SR_PE (1u << 0)
#define USART_SR_FE (1u << 1)
#define USART_SR_NF (1u << 2)
#define USART_SR_ORE (1u << 3)
#define USART_SR_RXNE (1u << 5)
#define USART_SR_TC (1u << 6)
#define USART_SR_TXE (1u << 7)
#define USART_CR1_RE (1u << 2)
#define USART_CR1_TE (1u << 3)
#define USART_CR1_RXNEIE (1u << 5)
#define USART_CR1_PS (1u << 9)
#define USART_CR1_PCE (1u << 10)
#define USART_CR1_M (1u << 12)
#define USART_CR1_UE (1u << 13)

#define SYST_CSR REG(0xE000E010u)
#define SYST_RVR REG(0xE000E014u)
#define SYST_CVR REG(0xE000E018u)
#define SCB_CPACR REG(0xE000ED88u)
#define SCB_AIRCR REG(0xE000ED0Cu)
#define SCB_VTOR REG(0xE000ED08u)
#define SCB_SCR REG(0xE000ED10u)
#define NVIC_ISER(n) REG(0xE000E100u + 4u * (n))
#define NVIC_ICER(n) REG(0xE000E180u + 4u * (n))
#define NVIC_ICPR(n) REG(0xE000E280u + 4u * (n))
#define NVIC_IPR(irq) (*(volatile uint8_t *)(0xE000E400u + (irq)))

/* O bit `bit` do registrador, pelo bit-band dos perifericos: o HAL liga assim o PLL, o HSI, o LSI... */
#define BITBAND_PERIPH(address, bit) REG(0x42000000u + ((address) - 0x40000000u) * 32u + (bit) * 4u)

/* O contador de ciclos do nucleo (DWT CYCCNT): a regua dos tempos */
#define DEMCR REG(0xE000EDFCu)
#define DWT_CTRL REG(0xE0001000u)
#define DWT_CYCCNT REG(0xE0001004u)
static inline void cycles_init(void)
{
    DEMCR |= 1u << 24;
    DWT_CYCCNT = 0;
    DWT_CTRL |= 1u;
}
static inline uint32_t cycles_now(void) { return DWT_CYCCNT; }
