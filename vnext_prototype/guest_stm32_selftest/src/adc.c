/* O ADC (RM0090, capitulo 13) com o DMA e um timer: um divisor, a referencia interna e a carga de um capacitor.
 *
 * Fora: 10k de 3,3 V e 10k do GND em PC3; PC4 - 10k - PC5, e 100 nF de PC5 ao GND. */
#include "selftest.h"

#define ADC1 0x40012000u
#define ADC_CCR REG(0x40012304u)
#define SR REG(ADC1 + 0x00)
#define CR1 REG(ADC1 + 0x04)
#define CR2 REG(ADC1 + 0x08)
#define SMPR1 REG(ADC1 + 0x0C)
#define SQR1 REG(ADC1 + 0x2C)
#define SQR3 REG(ADC1 + 0x34)
#define DR REG(ADC1 + 0x4C)
#define EOC 2u
#define TIM2 0x40000000u
#define DMA2 0x40026400u
#define STREAM0 (DMA2 + 0x10)

static uint32_t convert(uint32_t channel)
{
    SQR3 = channel;
    CR2 |= 1u << 30;
    return WAIT(SR & EOC, 100000) ? DR : 0xFFFFu;
}

static void fixed(void)
{
    const uint32_t divider = convert(13), from = cycles_now();
    SQR3 = 13;
    CR2 |= 1u << 30;
    while (!(SR & EOC)) {}
    const uint32_t cycles = cycles_now() - from; /* 84 + 12 ciclos de 21 MHz: 768 do processador */
    (void)DR;
    ADC_CCR |= 1u << 23;
    delay_us(10);
    const uint32_t reference = convert(17), calibrated = *(volatile uint16_t *)0x1FFF7A2Au;
    report("adc", divider >= 2040 && divider <= 2055 && cycles >= 768 && cycles < 830 && reference + 4 >= calibrated && reference <= calibrated + 4,
           "divisor %lu (2047), referencia %lu (%lu de fabrica), conversao em %lu ciclos (768)", divider, reference, calibrated, cycles);
}

/* TIM2 a 20 kHz -> ADC1 -> DMA2: 100 amostras da carga (RC = 1 ms), sem o programa no meio. */
static void charge(void)
{
    static uint16_t samples[100];
    GPIO_BSRR(PORT_C) = 1u << (4 + 16);
    delay_ms(10);
    RCC_AHB1ENR |= 1u << 22;
    REG(DMA2 + 0x08) = 0x3Du;
    REG(STREAM0 + 0x00) = 0;
    REG(STREAM0 + 0x04) = 100;
    REG(STREAM0 + 0x08) = ADC1 + 0x4C;
    REG(STREAM0 + 0x0C) = (uint32_t)samples;
    REG(STREAM0 + 0x00) = 1u << 13 | 1u << 11 | 1u << 10 | 1u; /* 16 bits, MINC, do periferico para a memoria */
    REG(TIM2 + 0x00) = 0;
    REG(TIM2 + 0x04) = 2u << 4; /* MMS: o update */
    REG(TIM2 + 0x08) = 0;
    REG(TIM2 + 0x0C) = 0;
    REG(TIM2 + 0x28) = 0;
    REG(TIM2 + 0x2C) = 4199;
    REG(TIM2 + 0x14) = 1; /* o PSC so' vale a partir de um update */
    SQR3 = 15;
    CR2 = 1u | 1u << 8 | 1u << 28 | 6u << 24; /* ADON, DMA, na subida do TIM2_TRGO */
    GPIO_BSRR(PORT_C) = 1u << 4;
    REG(TIM2 + 0x00) = 1;
    const bool done = WAIT(REG(DMA2) & 0x20u, 2000000);
    REG(TIM2 + 0x00) = 0;
    CR2 = 1;
    /* a amostra n e' de (n + 1) * 50 us: 4095 * (1 - e^-t). Em 1, 2 e 5 ms: 2588, 3541 e 4067 */
    report("adc_timer_dma", done && samples[19] + 25 >= 2588 && samples[19] <= 2588 + 25 && samples[39] + 25 >= 3541 && samples[39] <= 3541 + 25 &&
                                samples[99] + 12 >= 4067 && samples[99] <= 4067 + 12,
           "em 1, 2 e 5 ms: %u, %u e %u (2588, 3541 e 4067)", samples[19], samples[39], samples[99]);
}

void adc_tests(void)
{
    RCC_APB2ENR |= 1u << 8;
    RCC_APB1ENR |= 1u;
    pin_mode(PORT_C, 3, MODE_ANALOG);
    pin_mode(PORT_C, 5, MODE_ANALOG);
    pin_mode(PORT_C, 4, MODE_OUT);
    ADC_CCR = 1u << 16; /* PCLK2 / 4: 21 MHz */
    CR1 = 0;
    SQR1 = 0;
    SMPR1 = 4u * 0x1249249u; /* 84 ciclos nos canais 10 a 18 */
    CR2 = 1;
    delay_us(3);
    fixed();
    charge();
}
