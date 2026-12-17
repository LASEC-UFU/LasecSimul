/* Cargas de SPI do estudo. MODO: 1 laco TX+RX do bench; 2 so' TX com espera do TXE; 3 transfer() byte a byte (TXE, DR, RXNE, DR);
 * 4 DMA2 fluxo 3, CPU em WFI ate' o TC; 5 DMA com a CPU girando numa bandeira da RAM. BR: o divisor. TELA: prepara a ILI9341. */
#include "selftest.h"
#define SPI1 0x40013000u
#define CR1 REG(SPI1 + 0x00)
#define CR2 REG(SPI1 + 0x04)
#define SR REG(SPI1 + 0x08)
#define DR (*(volatile uint8_t *)(SPI1 + 0x0C))
#define DMA2 0x40026400u
#define S3 (DMA2 + 0x10 + 0x18 * 3)
static uint8_t frame[4096];
static volatile bool done;
static void pin_out(int pin) { REG(0x40020000u) = (REG(0x40020000u) & ~(3u << (2 * pin))) | 1u << (2 * pin); }
static void set(int pin, int v) { REG(0x40020018u) = 1u << (v ? pin : pin + 16); }
static void drain(void) { while (!(SR & 2u)) {} while (SR & 0x80u) {} (void)DR; (void)SR; }
static void cmd(uint8_t c) { drain(); set(3, 0); DR = c; drain(); set(3, 1); }
__attribute__((noinline)) static void poll_tx(const uint8_t *p, uint32_t n) { while (n--) { while (!(SR & 2u)) {} DR = *p++; } }
__attribute__((noinline)) static uint8_t transfer(uint8_t v) { while (!(SR & 2u)) {} DR = v; while (!(SR & 1u)) {} return DR; }
static void dma_done(void) { REG(DMA2 + 0x08) = 0x0F7D0F7Du; done = true; }
static void dma(const uint8_t *p, uint32_t n)
{
    done = false;
    REG(S3 + 0x04) = n; REG(S3 + 0x08) = SPI1 + 0x0C; REG(S3 + 0x0C) = (uint32_t)p;
    REG(S3 + 0x00) = 3u << 25 | 1u << 10 | 1u << 6 | 1u << 4 | 1u;
    while (!done) { if (MODO == 4) __asm volatile("wfi"); }
}
int main(void)
{
    cycles_init(); clock_168mhz(); tick_init(); console_init();
    for (uint32_t i = 0; i < sizeof frame; i++) frame[i] = (uint8_t)(i * 37u >> 3);
    RCC_APB2ENR |= 1u << 12; RCC_AHB1ENR |= 1u << 22 | 1u;
    pin_af(PORT_A, 5, 5); pin_af(PORT_A, 7, 5);
    pin_out(1); pin_out(3); pin_out(4); set(1, 1); set(3, 1); set(4, 0); /* RST, D/C, CS */
    CR1 = 1u << 2 | 1u << 9 | 1u << 8 | (uint32_t)BR << 3;
    if (MODO >= 4) { CR2 = 2u; irq_on(59, dma_done); } /* DMA2_Stream3 */
    CR1 |= 1u << 6;
    if (MODO < 4 && TELA) { cmd(0x11); delay_ms(5); cmd(0x29); cmd(0x2C); }
    if (MODO >= 4 && TELA) { CR2 = 0; cmd(0x11); delay_ms(5); cmd(0x29); cmd(0x2C); CR2 = 2u; }
    say("[BENCH] spi modo %d br %d", MODO, BR);
    while (!(USART_SR(USART1_BASE) & USART_SR_TC)) {}
    for (;;) {
        const uint32_t start = cycles_now();
        for (uint32_t sent = 0; sent < 65536u; sent += sizeof frame) {
            if (MODO == 1) { uint32_t i = 0; while (i < sizeof frame) { if (SR & 2u) DR = frame[i++]; if (SR & 1u) (void)DR; } }
            else if (MODO == 2) poll_tx(frame, sizeof frame);
            else if (MODO == 3) for (uint32_t i = 0; i < sizeof frame; i++) (void)transfer(frame[i]);
            else dma(frame, sizeof frame);
        }
        say("[V] %lu", (cycles_now() - start) / 655u); /* centesimos de ciclo por byte */
    }
}
