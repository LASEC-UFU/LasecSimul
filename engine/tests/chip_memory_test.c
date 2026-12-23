/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/chip_memory.h"
#include <stdio.h>
#include <stdlib.h>
static int failures;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s\n", __LINE__, #x); ++failures; } } while (0)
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
    LqChipMemory *memory = lq_chip_memory_create(&view);
    CHECK(memory != NULL);
    LqChipMemory *other = lq_chip_memory_create(&view);
    CHECK(other != NULL);
    /* A descriptor valid at the binary boundary may exceed the current bus
     * capability. Reject an unaligned late region after allocating earlier ones. */
    uint8_t *records = (uint8_t *)image + view.sections[LQ_CHIP_MEMORY - 1].offset;
    uint32_t last = lq_chip_count(&view, LQ_CHIP_MEMORY) - 1;
    uint8_t *base_low = records + last * 24 + 4;
    uint8_t saved = *base_low;
    *base_low = (uint8_t)(saved + 1);
    LqChipView unsupported;
    CHECK(lq_chip_open(&unsupported, image, (size_t)length));
    CHECK(lq_chip_memory_create(&unsupported) == NULL);
    LqChipMemory *storage = lq_chip_memory_create_storage(&unsupported);
    CHECK(storage != NULL && lq_chip_memory_bus(storage) == NULL);
    if (storage) {
        const LqChipMemoryRegion *r = lq_chip_memory_region(storage, last);
        const uint8_t byte = 0x39;
        CHECK(r && r->base % 4096 == 1);
        CHECK(lq_chip_memory_load(storage, r->base+r->size-1, &byte, 1) == LQ_MEM_OK);
        CHECK(((uint8_t *)r->host)[r->size-1] == byte);
        CHECK(lq_chip_memory_load(storage, r->base+r->size, &byte, 1) == LQ_MEM_UNMAPPED);
    }
    lq_chip_memory_destroy(storage);
    *base_low = saved;
    free(image);
    if (!memory) return 1;
    LqMemory *bus = lq_chip_memory_bus(memory);
    CHECK(lq_chip_memory_count(memory) == 6);
    for (uint32_t i = 0; i < lq_chip_memory_count(memory); ++i)
        CHECK((uintptr_t)lq_chip_memory_region(memory, i)->host % 4096 == 0);
    CHECK(!lq_chip_memory_region(memory, 6));
    uint32_t value;
    CHECK(lq_memory_read(bus, 0, 4, 0, &value, NULL) == LQ_MEM_OK && value == UINT32_MAX);
    CHECK(lq_memory_host(bus, 0, 4096, LQ_ACCESS_EXEC) == lq_memory_host(bus, 0x08000000, 4096, LQ_ACCESS_EXEC));
    const uint8_t firmware[] = {0x12, 0x34, 0x56, 0x78};
    CHECK(lq_chip_memory_load(memory, 0x08000000, firmware, 4) == LQ_MEM_OK);
    CHECK(lq_memory_read(bus, 0, 4, 0, &value, NULL) == LQ_MEM_OK && value == 0x78563412);
    if (other) CHECK(lq_memory_read(lq_chip_memory_bus(other), 0, 4, 0, &value, NULL) == LQ_MEM_OK && value == UINT32_MAX);
    CHECK(lq_memory_write(bus, 0, 0, 4, 0, NULL) == LQ_MEM_DENIED);
    CHECK(lq_chip_memory_load(memory, 0x080ffffe, firmware, 4) == LQ_MEM_UNMAPPED);
    CHECK(lq_memory_read(bus, 0x080ffffc, 4, 0, &value, NULL) == LQ_MEM_OK && value == UINT32_MAX);
    CHECK(lq_chip_memory_load(memory, UINT32_MAX, firmware, 4) == LQ_MEM_ARGUMENT);
    CHECK(lq_memory_read(bus, 0x20000000, 4, 0, &value, NULL) == LQ_MEM_OK && value == 0);
    CHECK(lq_memory_write(bus, 0x20000ffe, 0x12345678, 4, 0, NULL) == LQ_MEM_OK);
    CHECK(lq_memory_read(bus, 0x20000ffe, 4, 0, &value, NULL) == LQ_MEM_OK && value == 0x12345678);
    CHECK(!lq_memory_host(bus, 0x10000000, 4, LQ_ACCESS_EXEC));
    CHECK(lq_memory_read(bus, 0x1fff0000, 4, 0, &value, NULL) == LQ_MEM_OK && value == UINT32_MAX);
    CHECK(lq_chip_memory_load(memory, 0x1fffc000, firmware, 4) == LQ_MEM_OK);
    CHECK(lq_memory_write(bus, 0x1fffc000, 0, 4, 0, NULL) == LQ_MEM_DENIED);
    CHECK(lq_memory_read(bus, 0x40000000, 4, 0, &value, NULL) == LQ_MEM_UNMAPPED);
    lq_chip_memory_destroy(memory);
    lq_chip_memory_destroy(other);
    return failures != 0;
}
