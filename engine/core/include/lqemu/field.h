/* Integer register fields without implementation-defined signed shifts.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_FIELD_H
#define LQEMU_FIELD_H
#include <stdint.h>
#include <stdbool.h>

/* Constant-expression form for declaration-time masks. The shift is bounded
 * even for a zero-width field; valid nonempty fields have width 1..64. */
#define LQ_FIELD_LOW_MASK(width) ((UINT64_MAX >> ((64u - (width)) & 63u)) & (UINT64_C(0) - ((width) != 0)))
#define LQ_FIELD_MASK_CONST(start, width) (LQ_FIELD_LOW_MASK(width) << ((start) & 63u))
static inline bool lq_field_valid(unsigned start, unsigned width) {
    return start <= 64 && width <= 64 - start;
}
static inline uint64_t lq_field_mask(unsigned start, unsigned width) {
    return lq_field_valid(start, width) ? LQ_FIELD_MASK_CONST(start, width) : 0;
}
static inline uint64_t lq_field_extract(uint64_t word, unsigned start, unsigned width) {
    if (!width || start >= 64 || width > 64 - start) return 0;
    return (word >> start) & LQ_FIELD_LOW_MASK(width);
}
static inline int64_t lq_field_signed(uint64_t word, unsigned start, unsigned width) {
    if (!width || start >= 64 || width > 64 - start) return 0;
    uint64_t value = lq_field_extract(word, start, width);
    if (!(value & (UINT64_C(1) << (width - 1)))) return (int64_t)value;
    return -1 - (int64_t)((~value) & LQ_FIELD_LOW_MASK(width));
}
static inline uint64_t lq_field_deposit(uint64_t word, unsigned start, unsigned width, uint64_t value) {
    if (!width || start >= 64 || width > 64 - start) return word;
    uint64_t mask = lq_field_mask(start, width);
    return (word & ~mask) | ((value & LQ_FIELD_LOW_MASK(width)) << start);
}
#endif
