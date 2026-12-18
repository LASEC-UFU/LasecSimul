/* Independent bit-by-bit oracle. SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/bitmap.h"
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "qemu/processor.h"
#define W (sizeof(unsigned long) * CHAR_BIT)
#define N (16 * W)
static int failures;
static unsigned reference_tail_defects;
#define CHECK(x) do { if (!(x)) { if (failures++ < 12) fprintf(stderr, "%d: %s\n", __LINE__, #x); } } while (0)
static bool bit(const unsigned long *a, size_t n) { return ((a[n / W] >> (n % W)) & 1) != 0; }
static uint64_t random_state = 0xd849b631u;
static unsigned long random_word(void) { random_state ^= random_state << 13; random_state ^= random_state >> 7; random_state ^= random_state << 17; return (unsigned long)random_state; }
#ifdef LQ_BITMAP_REFERENCE
extern int ref_slow_bitmap_empty(const unsigned long *, long);
extern int ref_slow_bitmap_full(const unsigned long *, long);
extern int ref_slow_bitmap_equal(const unsigned long *, const unsigned long *, long);
extern int ref_slow_bitmap_intersects(const unsigned long *, const unsigned long *, long);
extern long ref_slow_bitmap_count_one(const unsigned long *, long);
extern int ref_slow_bitmap_and(unsigned long *, const unsigned long *, const unsigned long *, long);
extern int ref_slow_bitmap_andnot(unsigned long *, const unsigned long *, const unsigned long *, long);
extern void ref_slow_bitmap_or(unsigned long *, const unsigned long *, const unsigned long *, long);
extern void ref_slow_bitmap_xor(unsigned long *, const unsigned long *, const unsigned long *, long);
extern void ref_slow_bitmap_complement(unsigned long *, const unsigned long *, long);
extern void ref_bitmap_to_le(unsigned long *, const unsigned long *, long);
extern void ref_bitmap_from_le(unsigned long *, const unsigned long *, long);
extern void ref_bitmap_set(unsigned long *, long, long);
extern void ref_bitmap_clear(unsigned long *, long, long);
extern void ref_bitmap_set_atomic(unsigned long *, long, long);
extern bool ref_bitmap_test_and_clear(unsigned long *, long, long);
extern bool ref_bitmap_test_and_clear_atomic(unsigned long *, long, long);
extern void ref_bitmap_copy_and_clear_atomic(unsigned long *, unsigned long *, long);
extern void ref_bitmap_copy_with_src_offset(unsigned long *, const unsigned long *, unsigned long, unsigned long);
extern void ref_bitmap_copy_with_dst_offset(unsigned long *, const unsigned long *, unsigned long, unsigned long);
extern unsigned long ref_bitmap_find_next_zero_area(unsigned long *, unsigned long, unsigned long, unsigned long, unsigned long);
/* The isolated reference object's bit-search dependencies use a simple oracle. */
unsigned long find_next_bit(const unsigned long *a, unsigned long size, unsigned long at) { while (at < size && !bit(a, at)) ++at; return at; }
unsigned long find_next_zero_bit(const unsigned long *a, unsigned long size, unsigned long at) { while (at < size && bit(a, at)) ++at; return at; }
void g_assertion_message_expr(const char *domain, const char *file, int line, const char *func, const char *expr) {
    (void)domain; fprintf(stderr, "%s:%d %s: %s\n", file, line, func, expr); abort();
}
#endif
int main(void) {
    unsigned long a[18], b[18], d[18], e[18], before[18];
    for (unsigned trial = 0; trial < 1500; ++trial) {
        for (unsigned i = 0; i < 18; ++i) { a[i] = random_word(); b[i] = random_word(); }
        size_t n = random_word() % (N + 1), start = random_word() % (N + 1), count = random_word() % (N - start + 1);
        size_t ones = 0; bool equal = true, intersects = false;
        for (size_t i = 0; i < n; ++i) { ones += bit(a, i); equal &= bit(a, i) == bit(b, i); intersects |= bit(a, i) && bit(b, i); }
        CHECK(lq_bitmap_count(a, n) == ones && lq_bitmap_empty(a, n) == (ones == 0));
        CHECK(lq_bitmap_full(a, n) == (ones == n) && lq_bitmap_equal(a, b, n) == equal);
        CHECK(lq_bitmap_intersects(a, b, n) == intersects);
#ifdef LQ_BITMAP_REFERENCE
        CHECK((bool)ref_slow_bitmap_empty(a, (long)n) == (ones == 0));
        CHECK((bool)ref_slow_bitmap_full(a, (long)n) == (ones == n));
        CHECK((bool)ref_slow_bitmap_equal(a, b, (long)n) == equal);
        CHECK((bool)ref_slow_bitmap_intersects(a, b, (long)n) == intersects);
        CHECK(ref_slow_bitmap_count_one(a, (long)n) == (long)ones);
#endif
        for (unsigned op = 0; op < 5; ++op) {
            memset(d, 0x75, sizeof(d)); bool any = false;
            bool returned = lq_bitmap_combine(d, a, b, n, (LqBitmapOp)op);
            for (size_t i = 0; i < n; ++i) {
                bool x = bit(a, i), y = bit(b, i), want = op == 0 ? x && y : op == 1 ? x || y : op == 2 ? x != y : op == 3 ? x && !y : !x;
                any |= want; CHECK(bit(d, i) == want);
            }
            CHECK(returned == any && d[17] == (unsigned long)(~0UL / 255 * 0x75));
            memcpy(e, a, sizeof(e));
            CHECK(lq_bitmap_combine(e, e, b, n, (LqBitmapOp)op) == any && lq_bitmap_equal(d, e, n));
            memcpy(e, b, sizeof(e));
            CHECK(lq_bitmap_combine(e, a, e, n, (LqBitmapOp)op) == any && lq_bitmap_equal(d, e, n));
#ifdef LQ_BITMAP_REFERENCE
            bool storage_any = false;
            size_t storage_bits = n / W * W + (n % W ? W : 0);
            for (size_t i = 0; i < storage_bits; ++i) storage_any |= op == 0 ? bit(a, i) && bit(b, i) : bit(a, i) && !bit(b, i);
            if (op == 0) CHECK((bool)ref_slow_bitmap_and(e, a, b, (long)n) == storage_any);
            if (op == 1) ref_slow_bitmap_or(e, a, b, (long)n);
            if (op == 2) ref_slow_bitmap_xor(e, a, b, (long)n);
            if (op == 3) CHECK((bool)ref_slow_bitmap_andnot(e, a, b, (long)n) == storage_any);
            if (op == 4) ref_slow_bitmap_complement(e, a, (long)n);
            CHECK(lq_bitmap_equal(d, e, n)); // padding is not part of a bitmap's value
#endif
        }
        for (unsigned op = 0; op < 5; ++op) {
            memcpy(d, a, sizeof(d)); memcpy(e, a, sizeof(e));
            bool found = false, returned = false;
            for (size_t i = start; i < start + count; ++i) found |= bit(a, i);
            if (op == 0) lq_bitmap_set(d, start, count, true);
            if (op == 1) lq_bitmap_set(d, start, count, false);
            if (op == 2) returned = lq_bitmap_clear_test(d, start, count);
            if (op == 3) lq_bitmap_set_atomic(d, start, count);
            if (op == 4) returned = lq_bitmap_clear_test_atomic(d, start, count);
            if (op == 2 || op == 4) CHECK(returned == found);
            for (size_t i = 0; i < N; ++i) CHECK(bit(d, i) == (i >= start && i < start + count ? op == 0 || op == 3 : bit(a, i)));
#ifdef LQ_BITMAP_REFERENCE
            bool reference_return = false;
            if (op == 0) ref_bitmap_set(e, (long)start, (long)count);
            if (op == 1) ref_bitmap_clear(e, (long)start, (long)count);
            if (op == 2) reference_return = ref_bitmap_test_and_clear(e, (long)start, (long)count);
            if (op == 3) ref_bitmap_set_atomic(e, (long)start, (long)count);
            if (op == 4) CHECK(ref_bitmap_test_and_clear_atomic(e, (long)start, (long)count) == returned);
            if (op == 2 && start % W && count > W - start % W && (start + count) % W) {
                /* The legacy non-atomic routine retains its first-word mask
                 * at the last word. Its only current caller clears one bit.
                 * Record that defect; require exact equality for valid bits
                 * elsewhere and keep the new core's full-range oracle above. */
                bool differs = memcmp(d, e, sizeof(d)) != 0;
                reference_tail_defects += differs;
                size_t last_word = (start + count - 1) / W;
                bool reference_dirty = false;
                for (size_t i = 0; i < N; ++i) {
                    bool retained = i / W == last_word && i % W < start % W && i < start + count;
                    CHECK(bit(e, i) == (retained ? bit(a, i) : bit(d, i)));
                    reference_dirty |= bit(a, i) != bit(e, i);
                }
                CHECK(reference_return == reference_dirty);
            } else {
                CHECK(memcmp(d, e, sizeof(d)) == 0);
                if (op == 2) CHECK(reference_return == returned);
            }
#endif
        }
        memcpy(d, a, sizeof(d)); memcpy(e, a, sizeof(e));
        lq_bitmap_take_atomic(d, e, n);
        for (size_t i = 0; i < N; ++i) {
            if (i < n) CHECK(bit(d, i) == bit(a, i));
            CHECK(bit(e, i) == (i < n ? false : bit(a, i)));
        }
#ifdef LQ_BITMAP_REFERENCE
        unsigned long ref_dst[18], ref_src[18];
        memcpy(ref_dst, a, sizeof(a)); memcpy(ref_src, a, sizeof(a));
        ref_bitmap_copy_and_clear_atomic(ref_dst, ref_src, (long)n);
        CHECK(lq_bitmap_equal(d, ref_dst, n) && lq_bitmap_equal(e, ref_src, n));
        ref_bitmap_copy_with_src_offset(ref_dst, b, (unsigned long)start, (unsigned long)count);
        lq_bitmap_copy(d, 0, b, start, count);
        CHECK(lq_bitmap_equal(d, ref_dst, count));
        ref_bitmap_copy_with_dst_offset(ref_dst, b, (unsigned long)start, (unsigned long)count);
        lq_bitmap_copy(d, start, b, 0, count);
        for (size_t i = start; i < start + count; ++i) CHECK(bit(d, i) == bit(ref_dst, i));
#endif
        memcpy(d, a, sizeof(d)); memcpy(before, d, sizeof(d));
        size_t src = random_word() % (N - count + 1);
        lq_bitmap_copy(d, start, b, src, count);
        for (size_t i = 0; i < N; ++i) CHECK(bit(d, i) == (i >= start && i < start + count ? bit(b, src + i - start) : bit(before, i)));
        lq_bitmap_to_le(d, a, n); lq_bitmap_from_le(d, d, n);
        CHECK(lq_bitmap_equal(a, d, n));
#ifdef LQ_BITMAP_REFERENCE
        ref_bitmap_to_le(e, a, (long)n); lq_bitmap_to_le(d, a, n);
        CHECK(memcmp(d, e, (n / W + (n % W != 0)) * sizeof(*d)) == 0);
        ref_bitmap_from_le(e, e, (long)n); lq_bitmap_from_le(d, d, n);
        CHECK(lq_bitmap_equal(d, e, n));
#endif
        for (size_t mask = 0; mask <= 31; mask = mask * 2 + 1) {
            size_t area = random_word() % 48 + 1;
            size_t at = lq_bitmap_find_zero(a, N, start, area, mask);
            if (at <= N && area <= N - at) {
                CHECK((at & mask) == 0);
                for (size_t i = at; i < at + area; ++i) CHECK(!bit(a, i));
            }
            for (size_t candidate = (start + mask) & ~mask; candidate < at && candidate + area <= N; candidate += mask + 1) {
                bool occupied = false;
                for (size_t i = candidate; i < candidate + area; ++i) occupied |= bit(a, i);
                CHECK(occupied);
            }
#ifdef LQ_BITMAP_REFERENCE
            size_t ref = ref_bitmap_find_next_zero_area(a, (unsigned long)N, (unsigned long)start, (unsigned long)area, (unsigned long)mask);
            CHECK(at == ref || (at + area > N && ref + area > N)); // failure sentinel is any out-of-range area
#endif
        }
        cpu_relax();
    }
    memset(a, 0, sizeof(a));
    CHECK(lq_bitmap_find_zero(a, N, 0, N, 0) == 0);
    CHECK(lq_bitmap_find_zero(a, N, N, 1, 0) > N);
    memset(a, 0xff, sizeof(a));
    CHECK(lq_bitmap_find_zero(a, N, 0, 0, 0) == N);
    lq_bitmap_set(a, 7, 1, false);
    CHECK(lq_bitmap_find_zero(a, N, 0, 0, 0) == 7);
    CHECK(lq_bitmap_find_zero(a, N, 0, 0, 15) == 16);
    CHECK(!lq_bitmap_clear_test_atomic(a, 0, 0));
#ifdef LQ_BITMAP_REFERENCE
    for (size_t at = 0; at < N; ++at) {
        memset(a, 0xff, sizeof(a)); memcpy(b, a, sizeof(a));
        CHECK(lq_bitmap_clear_test(a, at, 1) == ref_bitmap_test_and_clear(b, (long)at, 1));
        CHECK(memcmp(a, b, sizeof(a)) == 0);
    }
#endif
    printf("bitmap (%zu-bit words): %d failures; %u legacy partial-tail defects observed\n", W, failures, reference_tail_defects);
    return failures != 0;
}
