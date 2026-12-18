/* Independently implemented word bitsets. SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/bitmap.h"
#include <limits.h>
#include <stdint.h>
#if defined(_MSC_VER)
#include <intrin.h>
#endif
#define LQ_WORD_BITS (sizeof(unsigned long) * CHAR_BIT)
static unsigned long lq_bits_mask(size_t bits) { return bits >= LQ_WORD_BITS ? ~0UL : bits ? (1UL << bits) - 1 : 0; }
static size_t lq_bits_chunk(size_t start, size_t count) {
    size_t room = LQ_WORD_BITS - start % LQ_WORD_BITS;
    return room < count ? room : count;
}
bool lq_bitmap_combine(unsigned long *dst, const unsigned long *a, const unsigned long *b, size_t bits, LqBitmapOp op) {
    unsigned long any = 0;
    for (size_t word = 0; bits; ++word) {
        size_t n = bits < LQ_WORD_BITS ? bits : LQ_WORD_BITS;
        unsigned long x = a[word], y = b ? b[word] : 0, value;
        switch (op) {
        case LQ_BITMAP_AND: value = x & y; break;
        case LQ_BITMAP_OR: value = x | y; break;
        case LQ_BITMAP_XOR: value = x ^ y; break;
        case LQ_BITMAP_ANDNOT: value = x & ~y; break;
        default: value = ~x; break;
        }
        value &= lq_bits_mask(n);
        dst[word] = value;
        any |= value;
        bits -= n;
    }
    return any != 0;
}
bool lq_bitmap_empty(const unsigned long *a, size_t bits) {
    for (size_t i = 0; bits; ++i) {
        size_t n = bits < LQ_WORD_BITS ? bits : LQ_WORD_BITS;
        if (a[i] & lq_bits_mask(n)) return false;
        bits -= n;
    }
    return true;
}
bool lq_bitmap_full(const unsigned long *a, size_t bits) {
    for (size_t i = 0; bits; ++i) {
        size_t n = bits < LQ_WORD_BITS ? bits : LQ_WORD_BITS;
        unsigned long mask = lq_bits_mask(n);
        if ((a[i] & mask) != mask) return false;
        bits -= n;
    }
    return true;
}
bool lq_bitmap_equal(const unsigned long *a, const unsigned long *b, size_t bits) {
    for (size_t i = 0; bits; ++i) {
        size_t n = bits < LQ_WORD_BITS ? bits : LQ_WORD_BITS;
        if ((a[i] ^ b[i]) & lq_bits_mask(n)) return false;
        bits -= n;
    }
    return true;
}
bool lq_bitmap_intersects(const unsigned long *a, const unsigned long *b, size_t bits) {
    for (size_t i = 0; bits; ++i) {
        size_t n = bits < LQ_WORD_BITS ? bits : LQ_WORD_BITS;
        if (a[i] & b[i] & lq_bits_mask(n)) return true;
        bits -= n;
    }
    return false;
}
size_t lq_bitmap_count(const unsigned long *a, size_t bits) {
    size_t result = 0;
    for (size_t i = 0; bits; ++i) {
        size_t n = bits < LQ_WORD_BITS ? bits : LQ_WORD_BITS;
        unsigned long value = a[i] & lq_bits_mask(n);
        while (value) { value &= value - 1; ++result; }
        bits -= n;
    }
    return result;
}
void lq_bitmap_set(unsigned long *map, size_t start, size_t bits, bool on) {
    while (bits) {
        size_t n = lq_bits_chunk(start, bits);
        unsigned long mask = lq_bits_mask(n) << (start % LQ_WORD_BITS);
        if (on) map[start / LQ_WORD_BITS] |= mask;
        else map[start / LQ_WORD_BITS] &= ~mask;
        bits -= n; start += n;
    }
}
bool lq_bitmap_clear_test(unsigned long *map, size_t start, size_t bits) {
    unsigned long any = 0;
    while (bits) {
        size_t n = lq_bits_chunk(start, bits);
        unsigned long mask = lq_bits_mask(n) << (start % LQ_WORD_BITS);
        unsigned long *word = &map[start / LQ_WORD_BITS];
        any |= *word & mask; *word &= ~mask;
        bits -= n; start += n;
    }
    return any != 0;
}
static unsigned long lq_bits_fetch_and(unsigned long *p, unsigned long mask) {
#if defined(_MSC_VER)
    return (unsigned long)_InterlockedAnd((volatile long *)p, (long)mask);
#else
    return __atomic_fetch_and(p, mask, __ATOMIC_SEQ_CST);
#endif
}
static void lq_bits_fetch_or(unsigned long *p, unsigned long mask) {
#if defined(_MSC_VER)
    (void)_InterlockedOr((volatile long *)p, (long)mask);
#else
    (void)__atomic_fetch_or(p, mask, __ATOMIC_SEQ_CST);
#endif
}
void lq_bitmap_set_atomic(unsigned long *map, size_t start, size_t bits) {
    while (bits) {
        size_t n = lq_bits_chunk(start, bits);
        lq_bits_fetch_or(&map[start / LQ_WORD_BITS], lq_bits_mask(n) << (start % LQ_WORD_BITS));
        bits -= n; start += n;
    }
}
bool lq_bitmap_clear_test_atomic(unsigned long *map, size_t start, size_t bits) {
    unsigned long any = 0;
    if (!bits) {
#if defined(_MSC_VER)
        volatile long ordering = 0;
        (void)_InterlockedExchange(&ordering, 0);
#else
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
    }
    while (bits) {
        size_t n = lq_bits_chunk(start, bits);
        unsigned long mask = lq_bits_mask(n) << (start % LQ_WORD_BITS);
        any |= lq_bits_fetch_and(&map[start / LQ_WORD_BITS], ~mask) & mask;
        bits -= n; start += n;
    }
    return any != 0;
}
void lq_bitmap_take_atomic(unsigned long *dst, unsigned long *src, size_t bits) {
    for (size_t word = 0; bits; ++word) {
        size_t n = bits < LQ_WORD_BITS ? bits : LQ_WORD_BITS;
        unsigned long mask = lq_bits_mask(n);
        dst[word] = lq_bits_fetch_and(&src[word], ~mask) & mask;
        bits -= n;
    }
}
size_t lq_bitmap_find_zero(const unsigned long *map, size_t size, size_t start, size_t count, size_t align_mask) {
    /* Candidate alignment is a power-of-two mask, matching allocation callers. */
    while (start <= size) {
        /* Skip occupied words before considering a candidate. This keeps
         * an almost-full allocation map proportional to words, not bits. */
        while (start < size) {
            size_t n = lq_bits_chunk(start, size - start);
            unsigned long free_bits = (~map[start / LQ_WORD_BITS] >> (start % LQ_WORD_BITS)) & lq_bits_mask(n);
            if (free_bits) {
                while (!(free_bits & 1)) { free_bits >>= 1; ++start; }
                break;
            }
            start += n;
        }
        if (start > SIZE_MAX - align_mask) return SIZE_MAX;
        start = (start + align_mask) & ~align_mask;
        if (count > SIZE_MAX - start) return SIZE_MAX;
        size_t end = start + count;
        if (end > size) return end;
        size_t at = start;
        while (at < end) {
            size_t n = lq_bits_chunk(at, end - at);
            unsigned long value = (map[at / LQ_WORD_BITS] >> (at % LQ_WORD_BITS)) & lq_bits_mask(n);
            if (value) {
                size_t bit = 0;
                while (!(value & 1)) { value >>= 1; ++bit; }
                start = at + bit + 1;
                break;
            }
            at += n;
        }
        if (at == end) return start;
    }
    return start;
}
void lq_bitmap_copy(unsigned long *dst, size_t dst_start, const unsigned long *src, size_t src_start, size_t bits) {
    while (bits) {
        size_t n = lq_bits_chunk(dst_start, bits), room = LQ_WORD_BITS - src_start % LQ_WORD_BITS;
        if (room < n) n = room;
        unsigned long mask = lq_bits_mask(n), value = (src[src_start / LQ_WORD_BITS] >> (src_start % LQ_WORD_BITS)) & mask;
        unsigned shift = (unsigned)(dst_start % LQ_WORD_BITS);
        unsigned long *word = &dst[dst_start / LQ_WORD_BITS];
        *word = (*word & ~(mask << shift)) | (value << shift);
        bits -= n; src_start += n; dst_start += n;
    }
}
void lq_bitmap_to_le(unsigned long *dst, const unsigned long *src, size_t bits) {
    size_t words = bits / LQ_WORD_BITS + (bits % LQ_WORD_BITS != 0);
    for (size_t i = 0; i < words; ++i) {
        unsigned long value = src[i];
        unsigned char *bytes = (unsigned char *)&dst[i];
        for (size_t j = 0; j < sizeof(value); ++j) { bytes[j] = (unsigned char)value; value >>= CHAR_BIT; }
    }
}
void lq_bitmap_from_le(unsigned long *dst, const unsigned long *src, size_t bits) {
    size_t words = bits / LQ_WORD_BITS + (bits % LQ_WORD_BITS != 0);
    for (size_t i = 0; i < words; ++i) {
        unsigned long value = 0;
        const unsigned char *bytes = (const unsigned char *)&src[i];
        for (size_t j = sizeof(value); j-- > 0;) value = (value << CHAR_BIT) | bytes[j];
        dst[i] = value;
    }
}
