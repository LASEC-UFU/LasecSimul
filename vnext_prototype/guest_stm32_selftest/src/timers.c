/* Os timers (RM0090, capitulos 17 a 20): interrupcao de periodo, PWM medido pela captura de outro timer, pulso unico,
 * encoder, contagem de pulsos externos, saidas complementares com tempo morto e break.
 *
 * Fios: PA6 (TIM3_CH1) - PB6 (TIM4_CH1); PC0-PA0 e PC1-PA1 (TIM5_CH1 e CH2, e o TIM8_ETR); PC2-PB12 (TIM1_BKIN).
 * O TIM1 fica ligado no fim, 10 kHz em PA8 e PB13: o script confere as bordas e o tempo morto de fora. */
#include "selftest.h"

#define TIM1 0x40010000u
#define TIM2 0x40000000u
#define TIM3 0x40000400u
#define TIM4 0x40000800u
#define TIM5 0x40000C00u
#define TIM7 0x40001400u
#define TIM8 0x40010400u
#define CR1(t) REG((t) + 0x00)
#define SMCR(t) REG((t) + 0x08)
#define DIER(t) REG((t) + 0x0C)
#define SR(t) REG((t) + 0x10)
#define EGR(t) REG((t) + 0x14)
#define CCMR1(t) REG((t) + 0x18)
#define CCER(t) REG((t) + 0x20)
#define CNT(t) REG((t) + 0x24)
#define PSC(t) REG((t) + 0x28)
#define ARR(t) REG((t) + 0x2C)
#define CCR1(t) REG((t) + 0x34)
#define CCR2(t) REG((t) + 0x38)
#define BDTR(t) REG((t) + 0x44)
#define UIF 1u
#define CC1IF 2u
#define CC2IF 4u
#define CC1OF (1u << 9)
#define BIF (1u << 7)

static volatile uint32_t tim2_updates, tim7_updates, breaks;
static void tim2_irq(void) { SR(TIM2) = ~UIF; tim2_updates++; }
static void tim7_irq(void) { SR(TIM7) = ~UIF; tim7_updates++; }
static void tim1_brk_irq(void)
{
    breaks++;
    REG(GPIO_BASE(PORT_C) + 0x18) = 1u << (2 + 16); /* a falha acabou: solta o BKIN, e so' entao o BIF sai */
    delay_us(1);
    SR(TIM1) = ~BIF;
}

static bool near(uint32_t value, uint32_t expected, uint32_t tolerance) { return value - expected + tolerance <= 2 * tolerance; }

/* Conta em `hz` (o relogio do timer e' o dobro do barramento, que esta' dividido), ate' `arr`. */
static void set_up(uint32_t timer, uint32_t hz, uint32_t arr)
{
    const uint32_t clock = 2 * (timer >= 0x40010000u ? pclk2 : pclk1);
    CR1(timer) = 0;
    SMCR(timer) = 0;
    DIER(timer) = 0;
    CCER(timer) = 0;
    PSC(timer) = clock / hz - 1u;
    ARR(timer) = arr;
    EGR(timer) = 1u;
    SR(timer) = 0;
}

static void period_interrupts(void)
{
    set_up(TIM2, 1000000, 999);
    set_up(TIM7, 10000, 2); /* 300 us, num timer basico */
    DIER(TIM2) = DIER(TIM7) = UIF;
    irq_on(28, tim2_irq);
    irq_on(55, tim7_irq);
    tim2_updates = tim7_updates = 0;
    CR1(TIM7) = 1;
    CR1(TIM2) = 1;
    while (!tim2_updates) {}
    const uint32_t from = cycles_now();
    while (tim2_updates < 21) __asm__ volatile("wfi");
    const uint32_t spent = cycles_now() - from, sevens = tim7_updates;
    CR1(TIM2) = CR1(TIM7) = 0;
    irq_off(28);
    irq_off(55);
    report("timer_periodo", near(spent, hclk / 50, 500) && near(sevens, 70, 1), "20 de 1 ms em %lu ciclos (esperado %lu); %lu de 300 us",
           spent, hclk / 50, sevens);
}

/* O TIM4 mede a onda do TIM3 pelo fio, no modo de entrada de PWM (18.3.7): a subida captura o periodo e zera o contador,
 * a descida captura o tempo em alto. Com o preload, a largura nova entra so' no periodo seguinte. */
static void pwm_input(uint32_t hz)
{
    set_up(TIM4, hz, 0xFFFF);
    CCMR1(TIM4) = 0x0201; /* CC1 em TI1, CC2 tambem */
    CCER(TIM4) = 0x0031;  /* CC1 na subida, CC2 na descida */
    SMCR(TIM4) = 0x0054;  /* TI1FP1 zera o contador */
    CR1(TIM4) = 1;
}
static void pwm_measured(void)
{
    set_up(TIM3, 42000000, 2099); /* 20 kHz */
    CCMR1(TIM3) = 0x0068;         /* PWM 1 com preload */
    CCR1(TIM3) = 525;
    CCER(TIM3) = 1;
    EGR(TIM3) = 1;
    pwm_input(42000000);
    CR1(TIM3) = 1;
    delay_us(500);
    const uint32_t period = CCR1(TIM4), high = CCR2(TIM4);
    CCR1(TIM3) = 1050;
    delay_us(200);
    const uint32_t wider = CCR2(TIM4);
    CCR1(TIM3) = 0; /* 0 %: nenhuma borda */
    delay_us(200);
    SR(TIM4) = 0;
    delay_us(200);
    const uint32_t silent = SR(TIM4) & (CC1IF | CC2IF);
    report("pwm_medido", near(period, 2100, 2) && near(high, 525, 2) && near(wider, 1050, 2) && !silent,
           "periodo %lu (2100), alto %lu (525) e %lu (1050), em 0%% capturas %lx", period, high, wider, silent);
    CR1(TIM3) = 0;
}

/* Um pulso de 200 us que comeca 100 us depois do disparo: PWM 2 num timer que para sozinho. */
static void one_pulse(void)
{
    set_up(TIM3, 1000000, 299);
    CCMR1(TIM3) = 0x0070;
    CCR1(TIM3) = 100;
    CCER(TIM3) = 1;
    pwm_input(1000000);
    const uint32_t from = cycles_now();
    CR1(TIM3) = 9; /* OPM e CEN */
    WAIT(SR(TIM4) & CC1IF, 1000000);
    const uint32_t delay = (cycles_now() - from) / (hclk / 1000000u);
    WAIT(SR(TIM4) & CC2IF, 1000000);
    const uint32_t width = CCR2(TIM4);
    delay_us(500);
    const bool stopped = !(CR1(TIM3) & 1u), single = !(SR(TIM4) & CC1OF);
    report("timer_pulso_unico", near(delay, 101, 2) && near(width, 200, 1) && stopped && single, "atraso %lu us, largura %lu us, parou=%d, um so'=%d",
           delay, width, stopped, single);
    CR1(TIM4) = CR1(TIM3) = 0;
}

/* WFE: dorme ate' um evento, sem interrupcao nenhuma. O TIM5 conta os microssegundos: o CYCCNT para com o nucleo. */
static void wait_for_event(void)
{
    const uint32_t tick = SYST_CSR;
    set_up(TIM5, 1000000, 0xFFFFFFFFu);
    CR1(TIM5) = 1;
    SYST_CSR = 0;

    /* a borda que o TIM3 faz em PA6 chega a PB6: a linha 6 do EXTI so' no EMR */
    SYSCFG_EXTICR(1) = (SYSCFG_EXTICR(1) & ~0xF00u) | 0x100u;
    set_up(TIM3, 1000000, 2999);
    CCMR1(TIM3) = 0x0070;
    CCR1(TIM3) = 2000;
    CCER(TIM3) = 1;
    EXTI_RTSR |= 1u << 6;
    EXTI_EMR |= 1u << 6;
    __asm__ volatile("sev\n wfe"); /* gasta o evento que as interrupcoes deixaram */
    uint32_t from = CNT(TIM5);
    CR1(TIM3) = 9;
    __asm__ volatile("wfe");
    const uint32_t by_pin = CNT(TIM5) - from;
    EXTI_EMR &= ~(1u << 6);
    EXTI_RTSR &= ~(1u << 6);
    EXTI_PR = 1u << 6;

    /* SEVONPEND: a interrupcao do TIM7 fica pendente, desligada no NVIC */
    SCB_SCR |= 1u << 4;
    set_up(TIM7, 1000000, 1499);
    DIER(TIM7) = UIF;
    __asm__ volatile("sev\n wfe");
    from = CNT(TIM5);
    CR1(TIM7) = 9;
    __asm__ volatile("wfe");
    const uint32_t by_pending = CNT(TIM5) - from;
    SCB_SCR &= ~(1u << 4);
    DIER(TIM7) = 0;
    SR(TIM7) = 0;
    irq_off(55);
    CR1(TIM3) = CR1(TIM5) = 0;
    SYST_CSR = tick;
    report("wfe", near(by_pin, 2001, 2) && near(by_pending, 1501, 2), "pelo pino em %lu us (2000), pela pendente em %lu us (1500)", by_pin, by_pending);
}

static void quadrature(uint32_t steps, bool forward)
{
    static const uint8_t states[4] = {0, 1, 3, 2}; /* A no bit 0, B no bit 1: A adiantado */
    static uint32_t position;
    while (steps--) {
        position += forward ? 1u : 3u;
        GPIO_BSRR(PORT_C) = states[position & 3u] | (3u << 16);
        delay_us(2);
    }
}
static void encoder(void)
{
    GPIO_BSRR(PORT_C) = 3u << 16;
    pin_mode(PORT_C, 0, MODE_OUT);
    pin_mode(PORT_C, 1, MODE_OUT);
    pin_af(PORT_A, 0, 2);
    pin_af(PORT_A, 1, 2);
    set_up(TIM5, 84000000, 0xFFFFFFFF);
    CCMR1(TIM5) = 0x0101;
    SMCR(TIM5) = 3; /* as bordas das duas entradas */
    CR1(TIM5) = 1;
    quadrature(160, true);
    const uint32_t up = CNT(TIM5), direction_up = CR1(TIM5) & 0x10u;
    quadrature(200, false);
    const int32_t down = (int32_t)CNT(TIM5);
    const bool counts_down = CR1(TIM5) & 0x10u;
    CR1(TIM5) = 0;
    report("timer_encoder", up == 160 && !direction_up && down == -40 && counts_down, "%lu passos a frente, %ld depois de 200 de volta, DIR %d/%d",
           up, down, direction_up != 0, counts_down);

    /* o mesmo pino como relogio externo de outro timer (modo 2, TIM8_ETR), um a cada duas subidas */
    quadrature(40 - 40 % 4, true);
    GPIO_BSRR(PORT_C) = 3u << 16;
    pin_af(PORT_A, 0, 3);
    set_up(TIM8, 168000000, 0xFFFF);
    SMCR(TIM8) = (1u << 14) | (1u << 12); /* ECE, ETPS /2 */
    CR1(TIM8) = 1;
    for (int i = 0; i < 50; i++) {
        GPIO_BSRR(PORT_C) = 1u;
        delay_us(1);
        GPIO_BSRR(PORT_C) = 1u << 16;
        delay_us(1);
    }
    const uint32_t counted = CNT(TIM8);
    CR1(TIM8) = 0;
    report("timer_relogio_externo", counted == 25, "%lu de 50 pulsos divididos por 2", counted);
}

/* 10 kHz, 25 %, com OC1 e OC1N e 100 ciclos (595 ns) de tempo morto. O break derruba as saidas na hora. */
static void complementary(void)
{
    pin_mode(PORT_C, 2, MODE_OUT);
    pin_af(PORT_A, 8, 1);
    pin_af(PORT_B, 13, 1);
    pin_af(PORT_B, 12, 1);
    set_up(TIM1, 168000000, 16799);
    CCMR1(TIM1) = 0x0068;
    CCR1(TIM1) = 4200;
    CCER(TIM1) = 5;
    EGR(TIM1) = 1;
    SR(TIM1) = 0;
    BDTR(TIM1) = 100u | (1u << 10) | (1u << 11) | (1u << 12) | (1u << 13) | (1u << 15); /* DTG, OSSI, OSSR, BKE, BKP alto, MOE */
    DIER(TIM1) = BIF;
    irq_on(24, tim1_brk_irq);
    CR1(TIM1) = 1;
    delay_us(110); /* no meio do trecho alto do segundo periodo */
    const bool high = (GPIO_IDR(PORT_A) >> 8) & 1u, low = !((GPIO_IDR(PORT_B) >> 13) & 1u);
    GPIO_BSRR(PORT_C) = 1u << 2; /* a falha */
    delay_us(5);
    const bool off = !((GPIO_IDR(PORT_A) >> 8) & 1u) && !(BDTR(TIM1) & (1u << 15));
    const uint32_t hits = breaks;
    BDTR(TIM1) |= 1u << 15;
    delay_us(100);
    const bool back = (GPIO_IDR(PORT_A) >> 8) & 1u;
    irq_off(24);
    report("timer_break", high && low && hits == 1 && off && back, "antes %d/%d, %lu interrupcao, desligou=%d, voltou=%d", high, low, hits, off, back);
}

void timer_tests(void)
{
    RCC_APB1ENR |= 0x3Fu;  /* TIM2 a TIM7 */
    RCC_APB2ENR |= 3u;     /* TIM1 e TIM8 */
    pin_af(PORT_A, 6, 2);
    pin_af(PORT_B, 6, 2);
    period_interrupts();
    pwm_measured();
    one_pulse();
    wait_for_event();
    encoder();
    complementary();
}
