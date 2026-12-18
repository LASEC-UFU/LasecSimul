/* Word-based bitsets. Caller owns storage; no allocations or locks.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_BITMAP_H
#define LQEMU_BITMAP_H
#include <stdbool.h>
#include <stddef.h>
typedef enum LqBitmapOp { LQ_BITMAP_AND, LQ_BITMAP_OR, LQ_BITMAP_XOR, LQ_BITMAP_ANDNOT, LQ_BITMAP_NOT } LqBitmapOp;
bool lq_bitmap_combine(unsigned long *, const unsigned long *, const unsigned long *, size_t, LqBitmapOp);
bool lq_bitmap_empty(const unsigned long *, size_t);
bool lq_bitmap_full(const unsigned long *, size_t);
bool lq_bitmap_equal(const unsigned long *, const unsigned long *, size_t);
bool lq_bitmap_intersects(const unsigned long *, const unsigned long *, size_t);
size_t lq_bitmap_count(const unsigned long *, size_t);
void lq_bitmap_set(unsigned long *, size_t, size_t, bool);
bool lq_bitmap_clear_test(unsigned long *, size_t, size_t);
void lq_bitmap_set_atomic(unsigned long *, size_t, size_t);
bool lq_bitmap_clear_test_atomic(unsigned long *, size_t, size_t);
void lq_bitmap_take_atomic(unsigned long *, unsigned long *, size_t);
size_t lq_bitmap_find_zero(const unsigned long *, size_t, size_t, size_t, size_t);
/* Slice copy preserves destination bits outside the requested range.
 * Source and destination must not overlap. */
void lq_bitmap_copy(unsigned long *, size_t, const unsigned long *, size_t, size_t);
/* Whole-word endian conversion, including the unused tail of the last word. */
void lq_bitmap_to_le(unsigned long *, const unsigned long *, size_t);
void lq_bitmap_from_le(unsigned long *, const unsigned long *, size_t);
#endif
