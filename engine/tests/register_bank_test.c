/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/register_bank.h"
#include <stdio.h>
#include <stdlib.h>
static int failures;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s\n", __LINE__, #x); ++failures; } } while (0)
static void store_word(uint8_t *record, unsigned word, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i) record[word * 4 + i] = (uint8_t)(value >> (i * 8));
}
int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    FILE *file = fopen(argv[1], "rb");
    if (!file || fseek(file, 0, SEEK_END)) return 2;
    long length = ftell(file);
    if (length <= 0 || fseek(file, 0, SEEK_SET)) return 2;
    void *image = malloc((size_t)length);
    if (!image || fread(image, 1, (size_t)length, file) != (size_t)length) return 2;
    fclose(file);
    LqChipView view;
    CHECK(lq_chip_open(&view, image, (size_t)length));
    CHECK(lq_chip_count(&view, LQ_CHIP_REGISTER) == 4);
    /* A changed descriptor must change behavior without changing IP code. */
    uint8_t *records = (uint8_t *)image + view.sections[LQ_CHIP_REGISTER - 1].offset;
    records[4 * 4] = 0x42; /* IDCODE reset low byte */
    uint32_t stride = view.sections[LQ_CHIP_REGISTER - 1].stride;
    records[stride + 6 * 4] = 0x03; /* CR writable low byte */
    CHECK(lq_chip_open(&view, image, (size_t)length));
    LqRegisterBank *variant = lq_register_bank_create(&view, "DBGMCU");
    CHECK(variant != NULL);
    if (variant) {
        uint32_t variant_value;
        LqMemory *variant_memory = lq_register_bank_memory(variant);
        CHECK(lq_memory_read(variant_memory, 0xe0042000, 4, 0, &variant_value, NULL) == LQ_MEM_OK && variant_value == 0x10076442);
        CHECK(lq_memory_write(variant_memory, 0xe0042004, UINT32_MAX, 4, 0, NULL) == LQ_MEM_OK);
        CHECK(lq_memory_read(variant_memory, 0xe0042004, 4, 0, &variant_value, NULL) == LQ_MEM_OK && variant_value == 3);
        lq_register_bank_destroy(variant);
    }
    records[4 * 4] = 0x13;
    records[stride + 6 * 4] = 0xe7;
    CHECK(lq_chip_open(&view, image, (size_t)length));
    if (view.version == 2) {
        uint8_t *status = records + stride * 2;
        store_word(status, 4, 0x8003);
        store_word(status, 7, 3);
        store_word(status, 8, 12);
        store_word(status, 9, 0x8000);
        CHECK(lq_chip_open(&view, image, (size_t)length));
        LqRegisterBank *effects = lq_register_bank_create(&view, "DBGMCU");
        CHECK(effects != NULL);
        if (effects) {
            LqMemory *bus = lq_register_bank_memory(effects);
            uint32_t data;
            CHECK(lq_memory_read(bus, 0xe0042008, 1, 0, &data, NULL) == LQ_MEM_OK && data == 3);
            CHECK(lq_memory_read(bus, 0xe0042009, 1, 0, &data, NULL) == LQ_MEM_OK && data == 0x80);
            CHECK(lq_memory_read(bus, 0xe0042009, 1, 0, &data, NULL) == LQ_MEM_OK && data == 0);
            CHECK(lq_memory_write(bus, 0xe0042008, 0x10b, 4, 0, NULL) == LQ_MEM_OK);
            CHECK(lq_memory_read(bus, 0xe0042008, 4, 0, &data, NULL) == LQ_MEM_OK && data == 0x108);
            CHECK(lq_memory_write(bus, 0xe0042008, 4, 1, 0, NULL) == LQ_MEM_OK);
            CHECK(lq_memory_read(bus, 0xe0042008, 4, 0, &data, NULL) == LQ_MEM_OK && data == 0x10c);
            lq_register_bank_reset(effects);
            CHECK(lq_memory_read(bus, 0xe0042008, 4, 0, &data, NULL) == LQ_MEM_OK && data == 0x8003);
            lq_register_bank_destroy(effects);
        }
        store_word(status, 4, 0); store_word(status, 7, 0); store_word(status, 8, 0); store_word(status, 9, 0);
        CHECK(lq_chip_open(&view, image, (size_t)length));
    }
    CHECK(!lq_register_bank_create(&view, "missing"));
    CHECK(!lq_register_bank_create(&view, "USART2"));
    LqRegisterBank *bank = lq_register_bank_create(&view, "DBGMCU");
    CHECK(bank != NULL);
    uint8_t ram[4096] = {0};
    LqMemory *physical = lq_memory_create();
    CHECK(lq_memory_map_direct(physical, 0x20000000, sizeof(ram), ram, 3) == LQ_MEM_OK);
    LqRegisterBank *shared = lq_register_bank_attach(physical, &view, "DBGMCU");
    CHECK(shared != NULL && lq_register_bank_memory(shared) == physical);
    CHECK(lq_register_bank_attach(physical, &view, "DBGMCU") == NULL);
    CHECK(lq_register_bank_attach(physical, &view, "USART2") == NULL);
    free(image); /* bank owns all runtime data, not descriptor pointers */
    if (!bank) return 1;
    LqMemory *memory = lq_register_bank_memory(bank);
    uint32_t base = lq_register_bank_base(bank), value;
    CHECK(base == 0xe0042000);
    CHECK(lq_memory_read(memory, base, 4, 1, &value, NULL) == LQ_MEM_OK && value == 0x10076413);
    CHECK(lq_memory_write(memory, base + 8, UINT32_MAX, 4, 2, NULL) == LQ_MEM_OK);
    CHECK(lq_memory_read(memory, base + 8, 4, 3, &value, NULL) == LQ_MEM_OK && value == 0x06e01dff);
    CHECK(lq_memory_write(memory, base + 9, 0, 1, 4, NULL) == LQ_MEM_OK);
    CHECK(lq_memory_read(memory, base + 8, 4, 5, &value, NULL) == LQ_MEM_OK && value == 0x06e000ff);
    lq_register_bank_reset(bank);
    CHECK(lq_memory_read(memory, base + 8, 4, 6, &value, NULL) == LQ_MEM_OK && value == 0);
    CHECK(lq_memory_read(memory, base, 4, 7, &value, NULL) == LQ_MEM_OK && value == 0x10076413);
    CHECK(lq_memory_write(physical, 0x20000000, 0x12345678, 4, 8, NULL) == LQ_MEM_OK);
    CHECK(lq_memory_write(physical, base + 4, 0xa5, 4, 9, NULL) == LQ_MEM_OK);
    CHECK(lq_memory_read(physical, base + 4, 4, 10, &value, NULL) == LQ_MEM_OK && value == 0xa5);
    CHECK(lq_memory_read(memory, base + 4, 4, 11, &value, NULL) == LQ_MEM_OK && value == 0);
    lq_register_bank_destroy(shared);
    CHECK(lq_memory_read(physical, base, 4, 12, &value, NULL) == LQ_MEM_UNMAPPED);
    CHECK(lq_memory_read(physical, 0x20000000, 4, 13, &value, NULL) == LQ_MEM_OK && value == 0x12345678);
    lq_memory_destroy(physical);
    lq_register_bank_destroy(bank);
    return failures != 0;
}
