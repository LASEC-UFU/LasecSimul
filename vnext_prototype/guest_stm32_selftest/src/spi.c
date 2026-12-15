/* O SPI (RM0090, capitulo 28): o SPI1 mestre fala com o SPI2 escravo pelos fios do circuito, nos quatro modos, com 8 e 16 bits, o
 * bit menos significativo primeiro, por DMA nos dois lados, so' recebendo, com o CRC, o NSS dos dois lados e os erros.
 *
 * Fios: PA5-PB10 (SCK), PB4-PB14 (MISO), PA7-PB15 (MOSI), PA4-PB12 (NSS, no fio do PC2). */
#include "selftest.h"

#define SPI1 0x40013000u
#define SPI2 0x40003800u
#define CR1(s) REG((s) + 0x00)
#define CR2(s) REG((s) + 0x04)
#define SR(s) REG((s) + 0x08)
#define DR(s) REG((s) + 0x0C)
#define CPHA 1u
#define CPOL 2u
#define MSTR (1u << 2)
#define BR(n) ((uint32_t)(n) << 3)
#define SPE (1u << 6)
#define LSBFIRST (1u << 7)
#define SSI (1u << 8)
#define SSM (1u << 9)
#define RXONLY (1u << 10)
#define DFF (1u << 11)
#define CRCNEXT (1u << 12)
#define CRCEN (1u << 13)
#define RXNE 1u
#define TXE 2u
#define CRCERR (1u << 4)
#define MODF (1u << 5)
#define OVR (1u << 6)
#define BSY (1u << 7)
#define RXDMAEN 1u
#define TXDMAEN 2u
#define SSOE 4u
#define RXNEIE (1u << 6)
#define TXEIE (1u << 7)

#define DMA1 0x40026000u
#define DMA2 0x40026400u
#define STREAM(d, n) ((d) + 0x10u + 0x18u * (n))

static uint16_t to_slave[64], to_master[64], at_slave[64], at_master[64];
static volatile uint32_t slave_out, slave_in, slave_count;

/* O escravo: o proximo dado logo que o registrador esvazia, o recebido logo que chega */
static void slave_irq(void)
{
    const uint32_t status = SR(SPI2);
    if (status & RXNE) {
        const uint16_t data = DR(SPI2);
        if (slave_in < 64) at_slave[slave_in++] = data;
    }
    if ((status & TXE) && (CR2(SPI2) & TXEIE)) {
        if (slave_out < slave_count) DR(SPI2) = to_master[slave_out++];
        else CR2(SPI2) &= ~TXEIE;
    }
}

static void fill(uint32_t mask)
{
    for (int i = 0; i < 64; i++) {
        to_slave[i] = (uint16_t)((i * 0x3D07u + 0xA55Au) & mask);
        to_master[i] = (uint16_t)((i * 0x1B35u + 0x3CC1u) & mask);
        at_slave[i] = at_master[i] = 0xFFFF;
    }
}
static uint32_t wrong(uint32_t count)
{
    uint32_t bad = 0;
    for (uint32_t i = 0; i < count; i++) bad += (at_slave[i] != to_slave[i]) + (at_master[i] != to_master[i]);
    return bad;
}

static void off(void)
{
    WAIT(!(SR(SPI1) & BSY), 100000);
    CR2(SPI2) = 0;
    /* o dado que esperava no transmissor sobrevive ao SPE: so' o reset pelo RCC o tira */
    RCC_APB2RSTR = 1u << 12;
    RCC_APB2RSTR = 0;
    RCC_APB1RSTR = 1u << 14;
    RCC_APB1RSTR = 0;
}

/* O escravo primeiro; o mestre, ao ligar, baixa o NSS e o seleciona. */
static void start(uint32_t mode, uint32_t count)
{
    slave_out = slave_in = 0;
    slave_count = count;
    CR1(SPI2) = mode;
    CR1(SPI2) = mode | SPE;
    CR2(SPI2) = RXNEIE | TXEIE;
    CR2(SPI1) = SSOE;
    CR1(SPI1) = mode | MSTR | BR(5);
    CR1(SPI1) = mode | MSTR | BR(5) | SPE; /* 84 MHz / 64: 1,3125 MHz */
    delay_us(2);
}

/* Como o HAL_SPI_TransmitReceive: escreve com TXE, le com RXNE. */
static uint32_t exchange(uint32_t count)
{
    const uint32_t from = cycles_now();
    uint32_t sent = 0, got = 0;
    while (got < count && cycles_now() - from < hclk / 100) {
        if (sent < count && sent < got + 2 && (SR(SPI1) & TXE)) DR(SPI1) = to_slave[sent++];
        if (SR(SPI1) & RXNE) at_master[got++] = DR(SPI1);
    }
    WAIT(!(SR(SPI1) & BSY), 100000);
    return (cycles_now() - from) * 1000u / (hclk / 1000000u); /* ns */
}

static void one_format(const char *name, uint32_t mode, uint32_t mask, uint32_t bits)
{
    fill(mask);
    start(mode, 16);
    const uint32_t ns = exchange(16), expected = 16 * bits * 16000 / 21; /* 762 ns por bit */
    delay_us(2);
    const uint32_t status = SR(SPI1) | SR(SPI2);
    report(name, !wrong(16) && slave_in == 16 && !(status & (OVR | MODF)) && ns >= expected && ns < expected + 1500,
           "%lu errados, %lu no escravo, SR=%02lx, %lu ns (esperado %lu)", wrong(16), slave_in, status, ns, expected);
    off();
}

/* DMA nos dois lados: 64 quadros de 8 bits a 10,5 MHz, sem um intervalo entre eles. */
static uint8_t tx1[64], rx1[64], tx2[64], rx2[64];
static void stream(uint32_t base, uint32_t channel, uint32_t spi, void *memory, uint32_t out)
{
    REG(base) = 0;
    REG(base + 4) = 64;
    REG(base + 8) = spi + 0x0C;
    REG(base + 12) = (uint32_t)memory;
    REG(base) = channel << 25 | 1u << 10 | out << 6;
    REG(base) |= 1u;
}
static void by_dma(void)
{
    uint32_t bad = 0;
    for (int i = 0; i < 64; i++) {
        tx1[i] = (uint8_t)(i * 29 + 3);
        tx2[i] = (uint8_t)(i * 71 + 5);
        rx1[i] = rx2[i] = 0;
    }
    RCC_AHB1ENR |= 3u << 21;
    REG(DMA1 + 0x08) = REG(DMA1 + 0x0C) = REG(DMA2 + 0x08) = REG(DMA2 + 0x0C) = 0x0F7D0F7Du;
    stream(STREAM(DMA1, 3), 0, SPI2, rx2, 0);
    stream(STREAM(DMA1, 4), 0, SPI2, tx2, 1);
    CR2(SPI2) = RXDMAEN | TXDMAEN;
    CR1(SPI2) = SPE;
    stream(STREAM(DMA2, 0), 3, SPI1, rx1, 0);
    stream(STREAM(DMA2, 3), 3, SPI1, tx1, 1);
    CR2(SPI1) = RXDMAEN | SSOE;
    CR1(SPI1) = MSTR | BR(2) | SPE;
    delay_us(2);
    const uint32_t from = cycles_now();
    CR2(SPI1) = RXDMAEN | TXDMAEN | SSOE;
    WAIT(REG(DMA2 + 0x00) & (1u << 5), 1000000); /* TCIF0: o ultimo recebido esta' na memoria */
    const uint32_t ns = (cycles_now() - from) * 1000u / (hclk / 1000000u);
    delay_us(2);
    for (int i = 0; i < 64; i++) bad += (rx1[i] != tx2[i]) + (rx2[i] != tx1[i]);
    report("spi_dma", !bad && ns >= 48760 && ns < 50500 && !((SR(SPI1) | SR(SPI2)) & OVR), "%lu errados em %lu ns (esperado 48762)", bad, ns);
    off();
}

/* So' recebendo, o relogio corre sozinho; o quadro em curso quando o SPE cai ainda chega. */
static void receive_only(void)
{
    uint32_t got = 0, bad = 0;
    fill(0xFF);
    slave_out = slave_in = 0;
    slave_count = 64;
    CR1(SPI2) = SPE;
    CR2(SPI2) = RXNEIE | TXEIE;
    delay_us(1);
    CR2(SPI1) = SSOE;
    CR1(SPI1) = MSTR | BR(5) | RXONLY;
    CR1(SPI1) = MSTR | BR(5) | RXONLY | SPE;
    while (got < 8 && WAIT(SR(SPI1) & RXNE, 100000)) {
        at_master[got++] = DR(SPI1);
        if (got == 7) {
            delay_us(1);
            CR1(SPI1) &= ~SPE;
        }
    }
    delay_us(20);
    for (uint32_t i = 0; i < got; i++) bad += at_master[i] != to_master[i];
    report("spi_so_recebe", got == 8 && !bad && !(SR(SPI1) & (RXNE | OVR | BSY)), "%lu recebidos, %lu errados, SR=%02lx", got, bad, SR(SPI1));
    off();
}

/* O CRC-8 de "123456789" com o polinomio 7 e' 0xF4; o escravo, sem CRC, o ve como um byte a mais, e devolve zeros (cujo CRC e' 0). */
static void crc(void)
{
    static const char text[] = "123456789";
    fill(0xFF);
    for (int i = 0; i < 64; i++) to_master[i] = 0;
    slave_out = slave_in = 0;
    slave_count = 64;
    CR1(SPI2) = SPE;
    CR2(SPI2) = RXNEIE | TXEIE;
    CR2(SPI1) = SSOE;
    CR1(SPI1) = MSTR | BR(5) | CRCEN | SPE;
    delay_us(2);
    for (int i = 0; i < 9; i++) {
        while (!(SR(SPI1) & TXE)) {}
        DR(SPI1) = text[i];
        if (i == 8) CR1(SPI1) |= CRCNEXT;
        if (i > 0) { while (!(SR(SPI1) & RXNE)) {} (void)DR(SPI1); }
    }
    for (int i = 0; i < 2; i++) { WAIT(SR(SPI1) & RXNE, 10000); (void)DR(SPI1); }
    WAIT(!(SR(SPI1) & BSY), 10000);
    delay_us(2);
    const bool good = slave_in == 10 && at_slave[8] == '9' && at_slave[9] == 0xF4 && REG(SPI1 + 0x18) == 0xF4 && !(SR(SPI1) & CRCERR);
    report("spi_crc", good, "%lu no escravo, o ultimo %02x, TXCRCR=%02lx RXCRCR=%02lx SR=%02lx", slave_in, at_slave[9], REG(SPI1 + 0x18),
           REG(SPI1 + 0x14), SR(SPI1));
    off();
}

static void faults(void)
{
    /* ninguem le: o primeiro fica, e o OVR sai lendo DR e depois SR */
    fill(0xFF);
    start(0, 16);
    for (int i = 0; i < 3; i++) {
        while (!(SR(SPI1) & TXE)) {}
        DR(SPI1) = to_slave[i];
    }
    while (!(SR(SPI1) & TXE)) {}
    while (SR(SPI1) & BSY) {}
    const uint32_t before = SR(SPI1), kept = DR(SPI1), middle = SR(SPI1), after = SR(SPI1);
    report("spi_overrun", (before & (OVR | RXNE)) == (OVR | RXNE) && kept == to_master[0] && (middle & OVR) && !(after & (OVR | RXNE)) && slave_in == 3,
           "SR=%02lx, ficou %02lx (%02x), depois %02lx e %02lx", before, kept, to_master[0], middle, after);
    off();

    /* o NSS de um mestre cai: ele deixa de ser mestre, ate' ler SR e escrever o CR1 */
    pin_mode(PORT_B, 12, MODE_OUT);
    GPIO_BSRR(PORT_B) = 1u << 12;
    CR2(SPI1) = 0;
    CR1(SPI1) = MSTR | BR(5) | SPE;
    delay_us(2);
    const bool master = CR1(SPI1) & MSTR;
    GPIO_BSRR(PORT_B) = 1u << (12 + 16);
    delay_us(2);
    const uint32_t fault = SR(SPI1), mode = CR1(SPI1);
    GPIO_BSRR(PORT_B) = 1u << 12;
    CR1(SPI1) = MSTR | BR(5) | SPE;
    delay_us(2);
    const uint32_t again = SR(SPI1), back = CR1(SPI1);
    report("spi_modf", master && (fault & MODF) && !(mode & (MSTR | SPE)) && !(again & MODF) && (back & (MSTR | SPE)) == (MSTR | SPE),
           "SR=%02lx CR1=%04lx, depois SR=%02lx CR1=%04lx", fault, mode, again, back);
    pin_af(PORT_B, 12, 5);
    off();
}

/* O RCC reseta um periferico so': o pino que ele dirigia solta, e os registradores voltam ao inicio. */
static void rcc_reset(void)
{
    CR2(SPI1) = SSOE;
    CR1(SPI1) = MSTR | BR(5) | SPE;
    delay_us(2);
    const bool low = !((GPIO_IDR(PORT_B) >> 12) & 1u); /* o NSS que o mestre segura */
    off();
    delay_us(2);
    const bool released = (GPIO_IDR(PORT_B) >> 12) & 1u;
    pin_mode(PORT_D, 2, MODE_OUT);
    RCC_AHB1RSTR = 1u << 3;
    RCC_AHB1RSTR = 0;
    report("rcc_reset_de_um", low && released && CR1(SPI1) == 0 && CR2(SPI1) == 0 && SR(SPI1) == TXE && GPIO_MODER(PORT_D) == 0 && GPIO_MODER(PORT_B) != 0,
           "NSS baixo=%d solto=%d CR1=%lx MODER da porta D=%lx", low, released, CR1(SPI1), GPIO_MODER(PORT_D));
}

void spi_tests(void)
{
    RCC_AHB1ENR |= 1u << 3;
    RCC_APB2ENR |= 1u << 12;
    RCC_APB1ENR |= 1u << 14;
    pin_mode(PORT_C, 2, MODE_IN);
    pin_mode(PORT_A, 8, MODE_IN); /* o TIM1, no fio do SCK do SPI2; i2c.c o liga de novo */
    pin_af(PORT_A, 5, 5), pin_af(PORT_B, 4, 5), pin_af(PORT_A, 7, 5), pin_af(PORT_A, 4, 5);
    pin_af(PORT_B, 10, 5), pin_af(PORT_B, 14, 5), pin_af(PORT_B, 15, 5), pin_af(PORT_B, 12, 5);
    pull(PORT_B, 12, PULL_UP); /* com o mestre desligado o NSS fica solto */
    irq_on(36, slave_irq);
    one_format("spi_modo0", 0, 0xFF, 8);
    one_format("spi_modo1", CPHA, 0xFF, 8);
    one_format("spi_modo2", CPOL, 0xFF, 8);
    one_format("spi_modo3", CPOL | CPHA, 0xFF, 8);
    one_format("spi_16_bits", DFF, 0xFFFF, 16);
    one_format("spi_lsb_primeiro", LSBFIRST, 0xFF, 8);
    receive_only();
    crc();
    faults();
    irq_off(36);
    by_dma();
    rcc_reset();
}
