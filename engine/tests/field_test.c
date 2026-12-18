/* A bit-by-bit model independent of mask/shift implementation.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/field.h"
#include <stdio.h>
static int failures;
#define CHECK(x) do { if (!(x)) { if (failures++ < 12) fprintf(stderr, "%d: %s\n", __LINE__, #x); } } while (0)
static uint64_t state = UINT64_C(0xf3b21862);
static uint64_t next_word(void) { state ^= state << 13; state ^= state >> 7; state ^= state << 17; return state; }
int main(void) {
    for (unsigned shift = 0; shift < 64; ++shift) for (unsigned width = 1; width <= 64 - shift; ++width) {
        uint64_t mask = 0;
        for (unsigned i = 0; i < width; ++i) mask |= UINT64_C(1) << (i + shift);
        CHECK(lq_field_mask(shift, width) == mask);
        for (unsigned trial = 0; trial < 32; ++trial) {
            uint64_t a = next_word(), b = next_word(), extract = 0, deposit = a;
            for (unsigned i = 0; i < width; ++i) {
                uint64_t bit = UINT64_C(1) << (i + shift);
                if (a & bit) extract |= UINT64_C(1) << i;
                if (b & (UINT64_C(1) << i)) deposit |= bit;
                else deposit &= ~bit;
            }
            CHECK(lq_field_extract(a, shift, width) == extract && lq_field_deposit(a, shift, width, b) == deposit);
            int64_t signed_value = 0;
            for (unsigned i = 0; i + 1 < width; ++i) if (extract & (UINT64_C(1) << i)) signed_value += INT64_C(1) << i;
            if (extract & (UINT64_C(1) << (width - 1))) {
                if (width == 64) signed_value = INT64_MIN + signed_value;
                else signed_value -= INT64_C(1) << (width - 1);
            }
            CHECK(lq_field_signed(a, shift, width) == signed_value);
        }
    }
    CHECK(lq_field_mask(64, 0) == 0 && lq_field_extract(UINT64_MAX, 64, 0) == 0);
    CHECK(lq_field_deposit(13, 64, 0, 99) == 13 && lq_field_signed(UINT64_MAX, 64, 0) == 0);
    CHECK(!lq_field_valid(65, 0) && !lq_field_valid(63, 2));
    CHECK(lq_field_mask(65, 1) == 0 && lq_field_extract(19, 63, 2) == 0 && lq_field_deposit(19, 63, 2, 3) == 19);
    printf("register fields: %d failures\n", failures);
    return failures != 0;
}
