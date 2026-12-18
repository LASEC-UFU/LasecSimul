/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/dbgmcu.h"
#include <stdio.h>
static int failures;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s\n", __LINE__, #x); ++failures; } } while (0)
int main(void)
{
    const uint32_t base = 0xe0042000;
    LqMemory *bus = lq_memory_create();
    LqDbgMcu ip;
    uint32_t value = 0;
    CHECK(lq_dbgmcu_map(bus, &ip, base, 0x10076413) == LQ_MEM_OK);
    CHECK(lq_memory_read(bus, base, 4, 17, &value, NULL) == LQ_MEM_OK && value == 0x10076413);
    CHECK(lq_memory_write(bus, base, 0, 4, 18, NULL) == LQ_MEM_OK);
    CHECK(lq_memory_read(bus, base, 4, 19, &value, NULL) == LQ_MEM_OK && value == 0x10076413);
    for (unsigned i = 1; i < 4; ++i) {
        uint32_t a = base + i * 4;
        uint32_t mask = ip.registers[i].writable;
        CHECK(lq_memory_write(bus, a, UINT32_MAX, 4, 20, NULL) == LQ_MEM_OK);
        CHECK(lq_memory_read(bus, a, 4, 21, &value, NULL) == LQ_MEM_OK && value == mask);
        /* A byte write changes only its lane; other writable lanes survive. */
        CHECK(lq_memory_write(bus, a + 1, 0, 1, 22, NULL) == LQ_MEM_OK);
        CHECK(lq_memory_read(bus, a, 4, 23, &value, NULL) == LQ_MEM_OK && value == (mask & ~0xff00u));
        CHECK(lq_memory_write(bus, a, 0, 2, 24, NULL) == LQ_MEM_OK);
        CHECK(lq_memory_read(bus, a, 4, 25, &value, NULL) == LQ_MEM_OK && value == (mask & ~0xffffu));
    }
    CHECK(lq_memory_read(bus, base + 16, 4, 26, &value, NULL) == LQ_MEM_UNMAPPED);
    CHECK(lq_memory_write(bus, base + 5, 1, 2, 27, NULL) == LQ_MEM_ALIGNMENT);
    lq_memory_destroy(bus);
    return failures != 0;
}
