/* Exact translation of the simulation's native clock records.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "clock_restore.h"

/* Binary64 clock values are nonnegative and below 2^63 ns. In units of the
 * smallest subnormal (2^-1074), their sum fits in 1138 bits. Eighteen words
 * suffice for current_global + saved_own - saved_global, without intermediate
 * floating-point cancellation or dependence on the host rounding mode. */
#define WORDS 18
static uint64_t bits(double value)
{
    uint64_t result;
    memcpy(&result, &value, sizeof(result));
    return result;
}

static void add_word(uint64_t *words, unsigned at, uint64_t value)
{
    while (value && at < WORDS) {
        uint64_t old = words[at];
        words[at++] += value;
        value = words[at - 1] < old;
    }
}

static void add_clock(uint64_t *words, double value)
{
    uint64_t raw = bits(value), mantissa = raw & ((UINT64_C(1) << 52) - 1);
    unsigned exponent = (raw >> 52) & 0x7ff;
    unsigned shift = exponent ? exponent - 1 : 0;
    if (exponent) {
        mantissa |= UINT64_C(1) << 52;
    }
    unsigned at = shift / 64, offset = shift % 64;
    add_word(words, at, mantissa << offset);
    if (offset) {
        add_word(words, at + 1, mantissa >> (64 - offset));
    }
}

static int compare(const uint64_t *a, const uint64_t *b)
{
    for (unsigned i = WORDS; i-- > 0;) {
        if (a[i] != b[i]) {
            return a[i] < b[i] ? -1 : 1;
        }
    }
    return 0;
}

static bool any_below(const uint64_t *words, unsigned bit)
{
    unsigned at = bit / 64, offset = bit % 64;
    for (unsigned i = 0; i < at; ++i) {
        if (words[i]) {
            return true;
        }
    }
    return offset && (words[at] & ((UINT64_C(1) << offset) - 1));
}

static int translate_legacy(double own, double old_global, double global,
                            double *out)
{
    uint64_t sum[WORDS] = {0}, minus[WORDS] = {0};
    add_clock(sum, global);
    add_clock(sum, own);
    add_clock(minus, old_global);
    if (compare(sum, minus) < 0) {
        return -ERANGE;
    }
    bool borrow = false;
    for (unsigned i = 0; i < WORDS; ++i) {
        uint64_t difference = sum[i] - minus[i];
        bool next = sum[i] < minus[i] || difference < borrow;
        sum[i] = difference - borrow;
        borrow = next;
    }
    unsigned top = WORDS;
    while (top && !sum[top - 1]) {
        --top;
    }
    uint64_t raw = 0;
    if (top) {
        unsigned highest = (top - 1) * 64 + 63 - __builtin_clzll(sum[top - 1]);
        if (highest <= 52) {
            raw = sum[0];
        } else {
            unsigned drop = highest - 52, at = drop / 64, offset = drop % 64;
            uint64_t mantissa = sum[at] >> offset;
            if (offset && at + 1 < WORDS) {
                mantissa |= sum[at + 1] << (64 - offset);
            }
            unsigned half = drop - 1;
            if ((sum[half / 64] & (UINT64_C(1) << (half % 64))) &&
                (any_below(sum, half) || (mantissa & 1))) {
                if (++mantissa == (UINT64_C(1) << 53)) {
                    mantissa >>= 1;
                    ++highest;
                }
            }
            raw = ((uint64_t)(highest - 51) << 52) |
                  (mantissa & ((UINT64_C(1) << 52) - 1));
        }
    }
    memcpy(out, &raw, sizeof(raw));
    return 0;
}

int lq_tcg_clock_translate(const LqTcgClockSample *saved,
                           const LqTcgClockSample *current,
                           LqTcgClockSample *out)
{
    if (!saved || !current || !out) {
        return -EINVAL;
    }
    uint8_t wire[LQ_TCG_CLOCK_WIRE_SIZE];
    int status = lq_tcg_clock_encode(saved, wire, sizeof(wire));
    if (!status) {
        status = lq_tcg_clock_encode(current, wire, sizeof(wire));
    }
    if (status) {
        return status;
    }
    if (saved->mode != current->mode ||
        saved->legacy_period_ps != current->legacy_period_ps ||
        saved->own.hz != current->own.hz ||
        saved->own.period_num != current->own.period_num) {
        return -EXDEV;
    }
    if (saved->reported_global_ns > current->reported_global_ns) {
        return -ERANGE;
    }
    LqTcgClockSample candidate = *current;
    if (saved->mode == LQ_TCG_CLOCK_RATIONAL) {
        int64_t phase = (int64_t)current->global.phase + (int64_t)saved->own.phase -
                        (int64_t)saved->global.phase;
        int64_t delta = saved->own.now_ps - saved->global.now_ps;
        if (phase < 0) {
            phase += (int64_t)saved->own.hz;
            --delta;
        } else if ((uint64_t)phase >= saved->own.hz) {
            phase -= (int64_t)saved->own.hz;
            ++delta;
        }
        if (__builtin_add_overflow(current->global.now_ps, delta,
                                   &candidate.own.now_ps)) {
            return -ERANGE;
        }
        candidate.own.phase = phase;
    } else {
        status = translate_legacy(saved->legacy_own_ns, saved->legacy_global_ns,
                                  current->legacy_global_ns,
                                  &candidate.legacy_own_ns);
    }
    if (!status) {
        status = lq_tcg_clock_encode(&candidate, wire, sizeof(wire));
    }
    if (!status) {
        *out = candidate;
    }
    return status;
}
