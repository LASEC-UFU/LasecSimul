/* Static MCU bitmap adapter. SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu/bitmap.h"
#include "lqemu/bitmap.h"
/* QEMU's AND/ANDNOT return also observes storage padding (as its unchanged
 * single-word inline does). Keep that compatibility at this boundary. */
static size_t lq_qemu_bitmap_storage(long n) {
    size_t word = sizeof(unsigned long) * CHAR_BIT;
    return (size_t)n / word * word + ((size_t)n % word ? word : 0);
}
int slow_bitmap_empty(const unsigned long *a, long n) { return lq_bitmap_empty(a, n); }
int slow_bitmap_full(const unsigned long *a, long n) { return lq_bitmap_full(a, n); }
int slow_bitmap_equal(const unsigned long *a, const unsigned long *b, long n) { return lq_bitmap_equal(a, b, n); }
int slow_bitmap_intersects(const unsigned long *a, const unsigned long *b, long n) { return lq_bitmap_intersects(a, b, n); }
long slow_bitmap_count_one(const unsigned long *a, long n) { return (long)lq_bitmap_count(a, n); }
int slow_bitmap_and(unsigned long *d, const unsigned long *a, const unsigned long *b, long n) { return lq_bitmap_combine(d, a, b, lq_qemu_bitmap_storage(n), LQ_BITMAP_AND); }
int slow_bitmap_andnot(unsigned long *d, const unsigned long *a, const unsigned long *b, long n) { return lq_bitmap_combine(d, a, b, lq_qemu_bitmap_storage(n), LQ_BITMAP_ANDNOT); }
void slow_bitmap_or(unsigned long *d, const unsigned long *a, const unsigned long *b, long n) { lq_bitmap_combine(d, a, b, n, LQ_BITMAP_OR); }
void slow_bitmap_xor(unsigned long *d, const unsigned long *a, const unsigned long *b, long n) { lq_bitmap_combine(d, a, b, n, LQ_BITMAP_XOR); }
void slow_bitmap_complement(unsigned long *d, const unsigned long *a, long n) { lq_bitmap_combine(d, a, NULL, n, LQ_BITMAP_NOT); }
void bitmap_set(unsigned long *m, long s, long n) { lq_bitmap_set(m, s, n, true); }
void bitmap_clear(unsigned long *m, long s, long n) { lq_bitmap_set(m, s, n, false); }
bool bitmap_test_and_clear(unsigned long *m, long s, long n) { return lq_bitmap_clear_test(m, s, n); }
void bitmap_set_atomic(unsigned long *m, long s, long n) { lq_bitmap_set_atomic(m, s, n); }
bool bitmap_test_and_clear_atomic(unsigned long *m, long s, long n) { return lq_bitmap_clear_test_atomic(m, s, n); }
void bitmap_copy_and_clear_atomic(unsigned long *d, unsigned long *s, long n) { lq_bitmap_take_atomic(d, s, n); }
unsigned long bitmap_find_next_zero_area(unsigned long *m, unsigned long size, unsigned long start, unsigned long n, unsigned long mask) { return (unsigned long)lq_bitmap_find_zero(m, size, start, n, mask); }
void bitmap_to_le(unsigned long *d, const unsigned long *s, long n) { lq_bitmap_to_le(d, s, n); }
void bitmap_from_le(unsigned long *d, const unsigned long *s, long n) { lq_bitmap_from_le(d, s, n); }
void bitmap_copy_with_src_offset(unsigned long *d, const unsigned long *s, unsigned long off, unsigned long n) { lq_bitmap_copy(d, 0, s, off, n); }
void bitmap_copy_with_dst_offset(unsigned long *d, const unsigned long *s, unsigned long off, unsigned long n) { lq_bitmap_copy(d, off, s, 0, n); }
