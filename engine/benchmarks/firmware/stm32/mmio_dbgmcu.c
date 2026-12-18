/* Real CPU accesses to the first owned MCU memory region.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "selftest.h"
#define DEBUG_BASE 0xe0042000u
int main(void)
{
    cycles_init(); clock_168mhz(); tick_init(); console_init();
    volatile uint32_t *words = (volatile uint32_t *)DEBUG_BASE;
    static const uint32_t masks[] = {0, 0xe7, 0x06e01dff, 0x00070003};
    unsigned word_errors = 0, read_lane_errors = 0, lane_errors = 0;
    uint32_t random = 0x13674829;
    for (unsigned round = 0; round < 32; ++round) {
        for (unsigned i = 0; i < 4; ++i) {
            random = random * 1664525u + 1013904223u;
            words[i] = random;
            uint32_t expected = i ? random & masks[i] : 0x10076413;
            if (words[i] != expected) ++word_errors;
            for (unsigned lane = 0; lane < 4; ++lane)
                if (*((volatile uint8_t *)words + i * 4 + lane) != ((expected >> (lane * 8)) & 255)) ++read_lane_errors;
            for (unsigned lane = 0; lane < 4; lane += 2)
                if (*(volatile uint16_t *)((uintptr_t)words + i * 4 + lane) != ((expected >> (lane * 8)) & 65535)) ++read_lane_errors;
        }
    }
    for (unsigned i = 1; i < 4; ++i) {
        words[i] = UINT32_MAX;
        *((volatile uint8_t *)words + i * 4 + 1) = 0;
        if (words[i] != (masks[i] & ~0xff00u)) ++lane_errors;
        *(volatile uint16_t *)((uintptr_t)words + i * 4) = 0;
        if (words[i] != (masks[i] & ~0xffffu)) ++lane_errors;
    }
    say("[MMIO] word_errors=%u read_lane_errors=%u lane_errors=%u id=%08lx", word_errors, read_lane_errors, lane_errors, words[0]);
    static volatile uint32_t bitword;
    volatile uint32_t *aliases = (volatile uint32_t *)(0x22000000u + ((uintptr_t)&bitword - 0x20000000u) * 32u);
    uint32_t expected = 0xa55aa55a;
    bitword = expected;
    unsigned bit_errors = 0;
    for (unsigned bit = 0; bit < 32; ++bit) {
        uint32_t value = bit * 7 + 2;
        aliases[bit] = value;
        expected = (expected & ~(1u << bit)) | ((value & 1u) << bit);
        if (aliases[bit] != (value & 1u) || bitword != expected) ++bit_errors;
    }
    aliases[0] = 3;
    if (bitword != (expected | 1u)) ++bit_errors;
    aliases[0] = 2;
    if (bitword != (expected & ~1u)) ++bit_errors;
    static volatile uint16_t ramcode[4] __attribute__((aligned(4)));
    ramcode[0] = 0x2001; /* movs r0, #1 */
    ramcode[1] = 0x4770; /* bx lr */
    ramcode[2] = 0x2003; /* a second translated function in the same RAM page */
    ramcode[3] = 0x4770;
    unsigned (*ramfunction)(void) = (unsigned (*)(void))((uintptr_t)ramcode | 1u);
    unsigned (*neighbor)(void) = (unsigned (*)(void))((uintptr_t)(ramcode + 2) | 1u);
    unsigned before = ramfunction();
    unsigned neighbor_before = neighbor();
    *(volatile uint32_t *)(0x22000000u + ((uintptr_t)ramcode - 0x20000000u) * 32u) = 0;
    unsigned after = ramfunction();
    ramcode[2] = 0x2002; /* regular store must still invalidate cached code */
    unsigned neighbor_after = neighbor();
    unsigned smc = before == 1 && after == 0 && neighbor_before == 3 && neighbor_after == 2;
    if (!smc) ++bit_errors;
    say("[BITBAND] errors=%u word=%08lx smc=%u", bit_errors, bitword, smc);
    say("[PRONTO]");
    for (;;) __asm__ volatile("wfi");
}
