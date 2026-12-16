/* O I2C (RM0090, capitulo 27). O I2C1 fala com uma memoria externa, pelas sequencias do manual (EV5 a EV8) que o HAL usa: por
 * espera, por interrupcao e por DMA. O I2C3 mestre e o I2C2 escravo, no mesmo barramento, mostram o outro lado: enderecos de 7 e
 * de 10 bits, o segundo endereco, a chamada geral, o SCL seguro pelo escravo, dois mestres.
 *
 * Fios: PB8 (SCL) e PB9 (SDA) a' memoria 0x50, com resistores externos; PA8-PB10 (SCL) e PC9-PB11 (SDA), com os internos. */
#include <string.h>
#include "selftest.h"

#define I2C1 0x40005400u
#define I2C2 0x40005800u
#define I2C3 0x40005C00u
#define CR1(i) REG((i) + 0x00)
#define CR2(i) REG((i) + 0x04)
#define OAR1(i) REG((i) + 0x08)
#define OAR2(i) REG((i) + 0x0C)
#define DR(i) REG((i) + 0x10)
#define SR1(i) REG((i) + 0x14)
#define SR2(i) REG((i) + 0x18)
#define CCR(i) REG((i) + 0x1C)
#define TRISE(i) REG((i) + 0x20)
#define PE (1u << 0)
#define ENGC (1u << 6)
#define START (1u << 8)
#define STOP (1u << 9)
#define ACK (1u << 10)
#define POS (1u << 11)
#define SWRST (1u << 15)
#define ITERREN (1u << 8)
#define ITEVTEN (1u << 9)
#define ITBUFEN (1u << 10)
#define DMAEN (1u << 11)
#define LAST (1u << 12)
#define SB (1u << 0)
#define ADDR (1u << 1)
#define BTF (1u << 2)
#define ADD10 (1u << 3)
#define STOPF (1u << 4)
#define RXNE (1u << 6)
#define TXE (1u << 7)
#define ARLO (1u << 9)
#define AF (1u << 10)
#define OVR (1u << 11)
#define MSL (1u << 0)
#define BUSY (1u << 1)
#define TRA (1u << 2)
#define GENCALL (1u << 4)
#define DUALF (1u << 7)
#define MEMORY 0x50u

#define DMA1 0x40026000u
#define STREAM(n) (DMA1 + 0x10u + 0x18u * (n))

static void setup(uint32_t i2c, uint32_t fast)
{
    CR1(i2c) = SWRST;
    CR1(i2c) = 0;
    CR2(i2c) = pclk1 / 1000000u;
    CCR(i2c) = fast ? 1u << 15 | pclk1 / 1200000u : pclk1 / 200000u; /* 400 kHz (2:1) ou 100 kHz */
    TRISE(i2c) = fast ? 13 : 43;
    CR1(i2c) = PE | ACK;
}

/* ------------------------------------------------------------------ o mestre, por espera */

static bool address(uint32_t i2c, uint32_t byte)
{
    CR1(i2c) |= START;
    if (!WAIT(SR1(i2c) & SB, 100000)) return false;
    DR(i2c) = byte;
    WAIT(SR1(i2c) & (ADDR | ADD10 | AF), 100000);
    if (SR1(i2c) & (ADDR | ADD10)) return true;
    SR1(i2c) = ~AF;
    CR1(i2c) |= STOP;
    WAIT(!(SR2(i2c) & MSL), 100000);
    return false;
}

static bool finish(uint32_t i2c)
{
    CR1(i2c) |= STOP;
    const bool ended = WAIT(!(CR1(i2c) & STOP), 100000);
    CR1(i2c) = PE | ACK;
    return ended;
}

static bool send(uint32_t i2c, const uint8_t *data, uint32_t count)
{
    for (uint32_t i = 0; i < count; i++) {
        if (!WAIT(SR1(i2c) & (TXE | AF), 1000000) || (SR1(i2c) & AF)) return false;
        DR(i2c) = data[i];
    }
    return WAIT(SR1(i2c) & (BTF | AF), 1000000) && !(SR1(i2c) & AF);
}

static bool master_write(uint32_t i2c, uint32_t device, const uint8_t *data, uint32_t count)
{
    if (!address(i2c, device << 1)) return false;
    (void)SR2(i2c);
    const bool good = send(i2c, data, count);
    return finish(i2c) && good;
}

/* Depois do endereco, como o HAL_I2C_Master_Receive: um, dois, e os tres ultimos tem cada um o seu jeito de dar o NACK a tempo. */
static bool receive(uint32_t i2c, uint32_t device, uint8_t *data, uint32_t count)
{
    if (count == 2) CR1(i2c) |= POS;
    if (!address(i2c, device << 1 | 1)) return false;
    if (count <= 2) CR1(i2c) &= ~ACK;
    (void)SR2(i2c);
    if (count == 1) CR1(i2c) |= STOP;
    while (count > 3) {
        if (!WAIT(SR1(i2c) & RXNE, 1000000)) return false;
        *data++ = DR(i2c);
        count--;
    }
    if (count == 3) {
        if (!WAIT(SR1(i2c) & BTF, 1000000)) return false;
        CR1(i2c) &= ~ACK;
        *data++ = DR(i2c);
        count--;
    }
    if (count == 2) {
        if (!WAIT(SR1(i2c) & BTF, 1000000)) return false;
        CR1(i2c) |= STOP;
        *data++ = DR(i2c);
    } else if (!WAIT(SR1(i2c) & RXNE, 1000000)) {
        return false;
    }
    *data = DR(i2c);
    const bool ended = WAIT(!(CR1(i2c) & STOP), 100000);
    CR1(i2c) = PE | ACK;
    return ended;
}

bool i2c_memory_read(uint8_t where, uint8_t *data, uint32_t count)
{
    if (!address(I2C1, MEMORY << 1)) return false;
    (void)SR2(I2C1);
    return send(I2C1, &where, 1) && receive(I2C1, MEMORY, data, count); /* START repetido */
}

static uint32_t ns_since(uint32_t from) { return (cycles_now() - from) * 1000u / (hclk / 1000000u); }

static void memory_test(const char *name, uint32_t fast, uint32_t bit_ns)
{
    static const uint8_t sizes[] = {1, 2, 3, 4, 16};
    uint8_t out[17], in[16];
    uint32_t wrong = 0;
    setup(I2C1, fast);
    out[0] = fast ? 0x20 : 0x80;
    for (int i = 1; i < 17; i++) out[i] = (uint8_t)(i * 37 + bit_ns);
    const uint32_t from = cycles_now();
    const bool written = master_write(I2C1, MEMORY, out, 17);
    const uint32_t ns = ns_since(from), expected = 18 * 9 * bit_ns + bit_ns * 3 / 2; /* START, 18 bytes, STOP */
    for (unsigned s = 0; s < sizeof sizes; s++) {
        memset(in, 0, sizeof in);
        if (!i2c_memory_read(out[0], in, sizes[s])) wrong += 100;
        for (int i = 0; i < sizes[s]; i++) wrong += in[i] != out[1 + i];
    }
    const bool free = WAIT(!(SR2(I2C1) & BUSY), 1000);
    report(name, written && !wrong && free && ns + 1500 >= expected && ns <= expected + 3000, "%lu errados, escrita em %lu ns (esperado %lu), livre=%d",
           wrong, ns, expected, free);
}

static void absent_device(void)
{
    setup(I2C1, 1);
    const uint32_t from = cycles_now();
    const bool there = address(I2C1, 0x23 << 1);
    const uint32_t ns = ns_since(from);
    CR1(I2C1) = PE | ACK;
    const bool next = address(I2C1, MEMORY << 1);
    (void)SR2(I2C1);
    finish(I2C1);
    report("i2c_sem_resposta", !there && next && ns > 23000 && ns < 30000 && !(SR1(I2C1) & AF), "respondeu=%d em %lu ns, o seguinte=%d", there, ns, next);
}

/* ------------------------------------------------------------------ o mestre, por interrupcao */

static volatile uint32_t it_step, it_count, it_errors, it_calls;
static uint8_t it_data[8];

/* Escreve 1 (o endereco na memoria), START repetido, le' 8: como o HAL_I2C_Mem_Read_IT */
static void master_event(void)
{
    const uint32_t status = SR1(I2C1);
    if (it_step && !(status & (SB | ADDR | RXNE))) return; /* o BTF da escrita fica ate' o START repetido sair */
    it_calls++;
    if (status & SB) {
        DR(I2C1) = MEMORY << 1 | (it_step ? 1 : 0);
    } else if (status & ADDR) {
        (void)SR2(I2C1);
        if (!it_step) DR(I2C1) = 0x20;
        else CR2(I2C1) |= ITBUFEN;
    } else if (!it_step && (status & BTF)) {
        it_step = 1;
        CR1(I2C1) |= START;
    } else if (status & RXNE) {
        const uint32_t left = 8 - it_count;
        if (left == 2) {
            CR1(I2C1) &= ~ACK;
            CR1(I2C1) |= STOP;
        }
        it_data[it_count++] = DR(I2C1);
        if (it_count == 8) CR2(I2C1) &= ~(ITEVTEN | ITBUFEN);
    }
}
static void master_error(void)
{
    it_errors |= SR1(I2C1);
    SR1(I2C1) = 0;
}

static void by_interrupt(void)
{
    uint8_t expected[8];
    uint32_t wrong = 0;
    setup(I2C1, 1);
    i2c_memory_read(0x20, expected, 8);
    it_step = it_count = it_errors = it_calls = 0;
    irq_on(31, master_event);
    irq_on(32, master_error);
    CR2(I2C1) |= ITEVTEN | ITERREN;
    const uint32_t from = cycles_now();
    CR1(I2C1) |= START;
    while (it_count < 8 && ns_since(from) < 2000000) __asm__ volatile("wfi");
    WAIT(!(SR2(I2C1) & BUSY), 10000);
    for (int i = 0; i < 8; i++) wrong += it_data[i] != expected[i];
    report("i2c_interrupcao", it_count == 8 && !wrong && !it_errors && it_calls == 13, "%lu lidos, %lu errados, %lu interrupcoes, erros=%04lx", it_count,
           wrong, it_calls, it_errors);
    irq_off(31);
    irq_off(32);
}

/* ------------------------------------------------------------------ o mestre, por DMA */

static void stream(uint32_t n, void *memory, uint32_t count, uint32_t out)
{
    REG(STREAM(n)) = 0;
    REG(STREAM(n) + 4) = count;
    REG(STREAM(n) + 8) = I2C1 + 0x10;
    REG(STREAM(n) + 12) = (uint32_t)memory;
    REG(STREAM(n)) = 1u << 25 | 1u << 10 | out << 6;
    REG(STREAM(n)) |= 1u;
}
static uint8_t dma_out[65], dma_in[64];
static void by_dma(void)
{
    uint32_t wrong = 0;
    setup(I2C1, 1);
    RCC_AHB1ENR |= 1u << 21;
    REG(DMA1 + 0x08) = REG(DMA1 + 0x0C) = 0x0F7D0F7Du;
    dma_out[0] = 0xA0;
    for (int i = 0; i < 64; i++) dma_out[1 + i] = (uint8_t)(i * 91 + 7), dma_in[i] = 0;
    stream(6, dma_out, 65, 1);
    CR2(I2C1) |= DMAEN;
    bool good = address(I2C1, MEMORY << 1);
    (void)SR2(I2C1);
    const uint32_t from = cycles_now();
    good &= WAIT(REG(DMA1 + 0x04) & (1u << 21), 10000000) && WAIT(SR1(I2C1) & BTF, 100000);
    const uint32_t ns = ns_since(from);
    CR2(I2C1) &= ~DMAEN;
    good &= finish(I2C1) && address(I2C1, MEMORY << 1);
    (void)SR2(I2C1);
    good &= send(I2C1, dma_out, 1);
    stream(0, dma_in, 64, 0);
    CR2(I2C1) |= DMAEN | LAST; /* o NACK do ultimo sai sozinho */
    good &= address(I2C1, MEMORY << 1 | 1);
    (void)SR2(I2C1);
    good &= WAIT(REG(DMA1 + 0x00) & (1u << 5), 10000000);
    CR2(I2C1) &= ~(DMAEN | LAST);
    good &= finish(I2C1);
    for (int i = 0; i < 64; i++) wrong += dma_in[i] != dma_out[1 + i];
    report("i2c_dma", good && !wrong && ns > 1461000 && ns < 1466000, "ok=%d, %lu errados, 65 bytes em %lu ns (esperado 1462500)", good, wrong, ns);
}

/* ------------------------------------------------------------------ o escravo, por interrupcao */

static uint8_t slave_got[32], slave_gives[32];
static volatile uint32_t slave_in, slave_out, slave_stops, slave_nacks, slave_flags, slave_selected, slave_errors, slave_delay_us;

static void slave_event(void)
{
    const uint32_t status = SR1(I2C2);
    if (status & ADDR) {
        slave_flags = SR2(I2C2);
        slave_selected++;
    }
    if (status & RXNE) {
        if (slave_delay_us) delay_us(slave_delay_us);
        slave_got[slave_in++ % 32] = DR(I2C2);
    }
    if ((status & TXE) && (SR2(I2C2) & TRA)) {
        if (slave_delay_us) delay_us(slave_delay_us);
        DR(I2C2) = slave_gives[slave_out++ % 32];
    }
    if (status & STOPF) {
        CR1(I2C2) = CR1(I2C2);
        slave_stops++;
    }
}
static void slave_error(void)
{
    const uint32_t status = SR1(I2C2);
    if (status & AF) slave_nacks++;
    slave_errors |= status & ~AF & 0xDF00u;
    SR1(I2C2) = 0;
}

static void slave_start(uint32_t oar1, uint32_t oar2, uint32_t cr1)
{
    setup(I2C3, 1);
    setup(I2C2, 1);
    OAR1(I2C2) = oar1;
    OAR2(I2C2) = oar2;
    CR1(I2C2) = PE | ACK | cr1;
    slave_in = slave_out = slave_stops = slave_nacks = slave_flags = slave_selected = slave_errors = slave_delay_us = 0;
    CR2(I2C2) |= ITEVTEN | ITBUFEN | ITERREN;
}

static uint32_t differences(const uint8_t *a, const uint8_t *b, uint32_t count)
{
    uint32_t wrong = 0;
    for (uint32_t i = 0; i < count; i++) wrong += a[i] != b[i];
    return wrong;
}

static void slave_tests(void)
{
    uint8_t out[16], in[16];
    for (int i = 0; i < 16; i++) out[i] = (uint8_t)(i * 53 + 0x81);
    for (int i = 0; i < 32; i++) slave_gives[i] = (uint8_t)(i * 29 + 0x47);
    irq_on(33, slave_event);
    irq_on(34, slave_error);

    slave_start(0x31 << 1, 0, 0);
    uint32_t from = cycles_now();
    bool good = master_write(I2C3, 0x31, out, 16);
    const uint32_t ns = ns_since(from);
    delay_us(20);
    report("i2c_escravo_recebe", good && slave_in == 16 && !differences(slave_got, out, 16) && slave_stops == 1 && slave_selected == 1 && !slave_errors &&
           slave_flags == BUSY && !(SR2(I2C2) & BUSY) && ns < 440000, "%lu recebidos, %lu errados, STOP=%lu SR2=%02lx erros=%04lx, %lu ns", slave_in,
           differences(slave_got, out, 16), slave_stops, slave_flags, slave_errors, ns);

    slave_start(0x31 << 1, 0, 0);
    good = receive(I2C3, 0x31, in, 16);
    delay_us(20);
    report("i2c_escravo_envia", good && !differences(in, slave_gives, 16) && slave_nacks == 1 && slave_selected == 1 && slave_flags == (BUSY | TRA) && !slave_errors,
           "%lu errados, NACK=%lu STOP=%lu SR2=%02lx erros=%04lx", differences(in, slave_gives, 16), slave_nacks, slave_stops, slave_flags, slave_errors);

    /* O escravo demora 60 us por byte e segura SCL: nada se perde, e o mestre anda no passo dele. */
    slave_start(0x31 << 1, 0, 0);
    slave_delay_us = 60;
    from = cycles_now();
    good = master_write(I2C3, 0x31, out, 8);
    const uint32_t slow = ns_since(from);
    memset(in, 0, sizeof in);
    good &= receive(I2C3, 0x31, in, 8);
    delay_us(200);
    report("i2c_scl_seguro", good && slave_in == 8 && !differences(slave_got, out, 8) && !differences(in, slave_gives, 8) && slow > 400000 && !slave_errors,
           "%lu e %lu errados, %lu ns, erros=%04lx", differences(slave_got, out, 8), differences(in, slave_gives, 8), slow, slave_errors);

    /* O segundo endereco e a chamada geral */
    slave_start(0x31 << 1, 0x45 << 1 | 1, ENGC);
    good = master_write(I2C3, 0x45, out, 2);
    delay_us(20);
    const uint32_t dual = slave_flags;
    good &= master_write(I2C3, 0, out + 2, 2);
    delay_us(20);
    const uint32_t general = slave_flags;
    const bool other = master_write(I2C3, 0x44, out, 1);
    report("i2c_dual_e_geral", good && !other && dual == (BUSY | DUALF) && general == (BUSY | GENCALL) && slave_in == 4 && !differences(slave_got, out, 4),
           "SR2=%02lx e %02lx, %lu recebidos, outro endereco=%d", dual, general, slave_in, other);

    /* 10 bits: 11110 A9 A8 0, A7-A0; para ler, START repetido e 11110 A9 A8 1 */
    slave_start(1u << 15 | 0x2A5, 0, 0);
    good = address(I2C3, 0xF4);
    const uint32_t header = SR1(I2C3);
    DR(I2C3) = 0xA5;
    good &= WAIT(SR1(I2C3) & ADDR, 100000);
    (void)SR2(I2C3);
    good &= send(I2C3, out, 3);
    memset(in, 0, sizeof in);
    CR1(I2C3) |= START;
    good &= WAIT(SR1(I2C3) & SB, 100000);
    DR(I2C3) = 0xF5;
    good &= WAIT(SR1(I2C3) & ADDR, 100000);
    CR1(I2C3) &= ~ACK;
    (void)SR2(I2C3);
    CR1(I2C3) |= STOP;
    good &= WAIT(SR1(I2C3) & RXNE, 100000);
    in[0] = DR(I2C3);
    delay_us(20);
    report("i2c_10_bits", good && (header & ADD10) && slave_in == 3 && !differences(slave_got, out, 3) && in[0] == slave_gives[0] && slave_selected == 2,
           "ADD10=%d, %lu recebidos, lido %02x, %lu selecoes, erros=%04lx", (header & ADD10) != 0, slave_in, in[0], slave_selected, slave_errors);
    irq_off(33);
    irq_off(34);
}

/* Dois mestres: um START com o barramento ocupado espera o STOP do outro; juntos, o que manda o 1 perde. */
static void two_masters(void)
{
    setup(I2C3, 1);
    setup(I2C2, 1);
    const bool idle = !(SR2(I2C2) & BUSY);
    CR1(I2C3) |= START;
    WAIT(SR1(I2C3) & SB, 100000);
    const bool busy = SR2(I2C2) & BUSY;
    CR1(I2C2) |= START;
    delay_us(20);
    const bool waited = !(SR1(I2C2) & SB);
    DR(I2C3) = 0x20 << 1;
    WAIT(SR1(I2C3) & AF, 100000);
    SR1(I2C3) = ~AF;
    CR1(I2C3) |= STOP;
    const bool then = WAIT(SR1(I2C2) & SB, 100000);
    DR(I2C2) = 0x20 << 1;
    WAIT(SR1(I2C2) & AF, 100000);
    SR1(I2C2) = ~AF;
    finish(I2C2);
    delay_us(5);
    report("i2c_barramento_ocupado", idle && busy && waited && then, "livre=%d ocupado=%d esperou=%d depois=%d", idle, busy, waited, then);

    /* Os dois esperam o mesmo STOP, e o START deles sai junto */
    setup(I2C2, 1);
    setup(I2C3, 1);
    CR1(I2C3) |= START;
    WAIT(SR1(I2C3) & SB, 100000);
    CR1(I2C2) |= START;
    DR(I2C3) = 0x20 << 1;
    WAIT(SR1(I2C3) & AF, 100000);
    SR1(I2C3) = ~AF;
    CR1(I2C3) |= STOP;
    CR1(I2C3) |= START;
    const bool both = WAIT(SR1(I2C2) & SB, 100000) && WAIT(SR1(I2C3) & SB, 100000);
    DR(I2C2) = 0x60 << 1;
    DR(I2C3) = 0x20 << 1;
    WAIT(SR1(I2C3) & (AF | ADDR | ARLO), 100000);
    const uint32_t loser = SR1(I2C2), loser_mode = SR2(I2C2), winner = SR1(I2C3), winner_mode = SR2(I2C3);
    SR1(I2C2) = ~ARLO;
    SR1(I2C3) = ~AF;
    finish(I2C3);
    delay_us(5);
    const bool clean = !(SR1(I2C2) & ARLO) && !(SR2(I2C2) & BUSY);
    report("i2c_arbitragem", both && (loser & ARLO) && !(loser_mode & MSL) && (winner & AF) && !(winner & ARLO) && (winner_mode & MSL) && clean,
           "juntos=%d, perdeu SR1=%04lx SR2=%02lx, ganhou SR1=%04lx SR2=%02lx, limpo=%d", both, loser, loser_mode, winner, winner_mode, clean);
}

static void open_drain(int port, int pin, uint32_t pulls)
{
    GPIO_OTYPER(port) |= 1u << pin;
    pull(port, pin, pulls);
    pin_af(port, pin, 4);
}

/* A memoria de 0x50 no I2C1 (PB8 e PB9), para quem so' quer usa-la (bench.c). */
void i2c_memory_open(uint32_t fast)
{
    RCC_AHB1ENR |= RCC_AHB1ENR_GPIOBEN; /* sem o relogio da porta, ela ignora a configuracao dos pinos */
    RCC_APB1ENR |= 1u << 21;
    open_drain(PORT_B, 8, PULL_NONE), open_drain(PORT_B, 9, PULL_NONE);
    setup(I2C1, fast);
}

void i2c_tests(void)
{
    pin_mode(PORT_A, 5, MODE_ANALOG); /* o SCK do SPI1, no mesmo fio que PB10 */
    RCC_APB1ENR |= 7u << 21;
    open_drain(PORT_B, 8, PULL_NONE), open_drain(PORT_B, 9, PULL_NONE);
    memory_test("i2c_memoria_100k", 0, 10000);
    memory_test("i2c_memoria_400k", 1, 2500);
    absent_device();
    by_interrupt();
    by_dma();

    open_drain(PORT_B, 10, PULL_UP), open_drain(PORT_B, 11, PULL_UP);
    open_drain(PORT_A, 8, PULL_UP), open_drain(PORT_C, 9, PULL_UP);
    slave_tests();
    two_masters();
    GPIO_OTYPER(PORT_A) &= ~(1u << 8); /* o PA8 volta ao TIM1, que o script mede */
    pull(PORT_A, 8, PULL_NONE);
    pin_af(PORT_A, 8, 1);
}
