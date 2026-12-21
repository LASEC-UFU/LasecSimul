/* Binary image validation at the real C boundary. SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/chip.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s\n", __LINE__, #x); ++failures; } } while (0)
static void put(uint8_t *p, unsigned word, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) p[word * 4 + i] = (uint8_t)(value >> (8 * i));
}
int main(int argc, char **argv) {
    if (argc != 2) return 2;
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 2;
    if (fseek(f, 0, SEEK_END)) return 2;
    long length = ftell(f);
    if (length < 1 || fseek(f, 0, SEEK_SET)) return 2;
    size_t size = (size_t)length;
    uint8_t *image = malloc(size), *bad = malloc(size);
    if (!image || !bad) return 2;
    if (fread(image, 1, size, f) != size) return 2;
    fclose(f);
    LqChipView view;
    CHECK(lq_chip_open(&view, image, size));
    CHECK(strcmp(lq_chip_name(&view), "stm32f405rg") == 0);
    CHECK(lq_chip_count(&view, LQ_CHIP_MEMORY) == 6);
    CHECK(lq_chip_count(&view, LQ_CHIP_PERIPHERAL) == 47);
    CHECK(lq_chip_count(&view, LQ_CHIP_IRQ) == 61);
    CHECK(lq_chip_count(&view, LQ_CHIP_DMA) == 92);
    CHECK(lq_chip_count(&view, LQ_CHIP_REGISTER) == 4);
    /* Binary consumers must reject overlapping registers independently of XML. */
    memcpy(bad, image, size);
    uint32_t registers = view.sections[LQ_CHIP_REGISTER - 1].offset;
    put(bad + registers + view.sections[LQ_CHIP_REGISTER - 1].stride, 2, 0);
    LqChipView overlap;
    CHECK(!lq_chip_open(&overlap, bad, size));
    if (view.version >= 2) {
        memcpy(bad, image, size);
        put(bad + registers, 7, 1); /* IDCODE has no writable bits */
        CHECK(!lq_chip_open(&overlap, bad, size));
        memcpy(bad, image, size);
        uint32_t cr = registers + view.sections[LQ_CHIP_REGISTER - 1].stride;
        put(bad + cr, 7, 1); put(bad + cr, 8, 1); /* W1C/W1S overlap */
        CHECK(!lq_chip_open(&overlap, bad, size));
    }
    unsigned package_pins = 0;
    for (uint32_t i = 0; i < lq_chip_count(&view, LQ_CHIP_PIN); ++i)
        package_pins += lq_chip_word(lq_chip_record(&view, LQ_CHIP_PIN, i), 2) == LQ_CHIP_NONE;
    CHECK(package_pins == 52);
    bool uart_found = false;
    for (uint32_t i = 0; i < lq_chip_count(&view, LQ_CHIP_PERIPHERAL); ++i) {
        const uint8_t *r = lq_chip_record(&view, LQ_CHIP_PERIPHERAL, i);
        if (!strcmp(lq_chip_string(&view, lq_chip_word(r, 0)), "USART2")) {
            uart_found = true;
            CHECK(lq_chip_word(r, 3) == 0x40004400);
            CHECK(lq_chip_word(r, 4) == 0x400);
        }
    }
    CHECK(uart_found);
    CHECK(lq_chip_record(&view, LQ_CHIP_CPU, 1) == NULL);
    CHECK(lq_chip_record(&view, (LqChipSection)99, 0) == NULL);
    CHECK(lq_chip_string(&view, view.string_bytes) == NULL);
    uint32_t clocks = view.sections[LQ_CHIP_CLOCK - 1].offset;
    uint32_t irq = view.sections[LQ_CHIP_IRQ - 1].offset;
    uint32_t peripheral = view.sections[LQ_CHIP_PERIPHERAL - 1].offset;
    /* Reject every truncation, including a header-only file. */
    for (size_t n = 0; n < size; ++n) {
        CHECK(!lq_chip_open(&view, image, n));
        CHECK(view.image == NULL);
    }
    memcpy(bad, image, size);
    bad[0] ^= 1;
    CHECK(!lq_chip_open(&view, bad, size));
    memcpy(bad, image, size);
    put(bad + 32, 3, UINT32_MAX); /* forged count must not wrap */
    CHECK(!lq_chip_open(&view, bad, size));
    memcpy(bad, image, size);
    put(bad + 32 + 16, 2, 0); /* section aliases header */
    CHECK(!lq_chip_open(&view, bad, size));
    CHECK(lq_chip_open(&view, image, size));
    memcpy(bad, image, size);
    put(bad + clocks, 1, 0); /* self-parent */
    CHECK(!lq_chip_open(&view, bad, size));
    memcpy(bad, image, size);
    put(bad + irq, 1, 96); /* outside NVIC */
    CHECK(!lq_chip_open(&view, bad, size));
    memcpy(bad, image, size);
    put(bad + peripheral, 0, 1); /* string offset inside a string is checked below */
    put(bad + peripheral, 5, UINT32_MAX); /* invalid clock */
    CHECK(!lq_chip_open(&view, bad, size));
    CHECK(!lq_chip_open(NULL, image, size));
    CHECK(!lq_chip_open(&view, NULL, size));
    free(bad);
    free(image);
    printf("chip image: %d failures\n", failures);
    return failures ? 1 : 0;
}
