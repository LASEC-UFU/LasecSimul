/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu/bswap.h"
#include <math.h>
#include <float.h>
#include "clock_wire.h"

G_STATIC_ASSERT(sizeof(double) == 8 && DBL_MANT_DIG == 53 && DBL_MAX_EXP == 1024);

static uint64_t double_bits(double value)
{
    uint64_t bits;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

static double bits_double(uint64_t bits)
{
    double value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

static bool clock_valid(const LqClock *clock)
{
    return clock->now_ps >= 0 && clock->now_ps < LQ_TIME_NEVER &&
           clock->hz && clock->hz <= clock->period_num &&
           clock->period_num <= UINT64_C(1000000000000000) &&
           clock->phase < clock->hz;
}

static bool clock_zero(const LqClock *clock)
{
    return !clock->now_ps && !clock->phase && !clock->hz && !clock->period_num;
}

static int validate(const LqTcgClockSample *s)
{
    int64_t own, global, absolute;
    if (s->mode == LQ_TCG_CLOCK_LEGACY) {
        if (!clock_zero(&s->own) || !clock_zero(&s->global)) {
            return -EBADMSG;
        }
        if (!isfinite(s->legacy_own_ns) || !isfinite(s->legacy_global_ns) ||
            !isfinite(s->legacy_period_ps) || s->legacy_period_ps <= 0 ||
            s->legacy_own_ns < 0 || s->legacy_global_ns < 0 ||
            s->legacy_own_ns >= 0x1p63 || s->legacy_global_ns >= 0x1p63) {
            return -ERANGE;
        }
        own = s->legacy_own_ns;
        global = s->legacy_global_ns;
    } else if (s->mode == LQ_TCG_CLOCK_RATIONAL) {
        if (double_bits(s->legacy_own_ns) || double_bits(s->legacy_global_ns) ||
            double_bits(s->legacy_period_ps)) {
            return -EBADMSG;
        }
        if (!clock_valid(&s->own) || !clock_valid(&s->global)) {
            return -ERANGE;
        }
        /* The native getter normalizes both copies to the effective rate. */
        if (s->own.hz != s->global.hz ||
            s->own.period_num != s->global.period_num) {
            return -EBADMSG;
        }
        own = s->own.now_ps / 1000;
        global = s->global.now_ps / 1000;
    } else {
        return -EPROTONOSUPPORT;
    }
    if (__builtin_add_overflow(own, s->bias_ns, &absolute) || absolute < 0 ||
        __builtin_add_overflow(global, s->bias_ns, &global) || global < 0) {
        return -ERANGE;
    }
    return global == s->reported_global_ns ? 0 : -EBADMSG;
}

static void put_clock(uint8_t *p, const LqClock *clock)
{
    stq_be_p(p, clock->now_ps);
    stq_be_p(p + 8, clock->phase);
    stq_be_p(p + 16, clock->hz);
    stq_be_p(p + 24, clock->period_num);
}

static LqClock get_clock(const uint8_t *p)
{
    return (LqClock) {
        .now_ps = (int64_t)ldq_be_p(p), .phase = ldq_be_p(p + 8),
        .hz = ldq_be_p(p + 16), .period_num = ldq_be_p(p + 24),
    };
}

int lq_tcg_clock_encode(const LqTcgClockSample *s, void *buf, size_t size)
{
    if (!s || !buf || size != LQ_TCG_CLOCK_WIRE_SIZE) {
        return -EINVAL;
    }
    int status = validate(s);
    if (status) {
        return status;
    }
    uint8_t wire[LQ_TCG_CLOCK_WIRE_SIZE] = {0};
    stl_be_p(wire, s->mode);
    stq_be_p(wire + 8, s->bias_ns);
    stq_be_p(wire + 16, s->reported_global_ns);
    stq_be_p(wire + 24, double_bits(s->legacy_own_ns));
    stq_be_p(wire + 32, double_bits(s->legacy_global_ns));
    stq_be_p(wire + 40, double_bits(s->legacy_period_ps));
    put_clock(wire + 48, &s->own);
    put_clock(wire + 80, &s->global);
    memcpy(buf, wire, sizeof(wire));
    return 0;
}

int lq_tcg_clock_decode(const void *buf, size_t size, LqTcgClockSample *out)
{
    if (!buf || !out) {
        return -EINVAL;
    }
    if (size != LQ_TCG_CLOCK_WIRE_SIZE) {
        return -EBADMSG;
    }
    const uint8_t *wire = buf;
    if (ldl_be_p(wire + 4) || ldq_be_p(wire + 112) || ldq_be_p(wire + 120)) {
        return -EBADMSG;
    }
    LqTcgClockSample s = {
        .mode = ldl_be_p(wire), .bias_ns = (int64_t)ldq_be_p(wire + 8),
        .reported_global_ns = (int64_t)ldq_be_p(wire + 16),
        .legacy_own_ns = bits_double(ldq_be_p(wire + 24)),
        .legacy_global_ns = bits_double(ldq_be_p(wire + 32)),
        .legacy_period_ps = bits_double(ldq_be_p(wire + 40)),
        .own = get_clock(wire + 48), .global = get_clock(wire + 80),
    };
    int status = validate(&s);
    if (!status) {
        *out = s;
    }
    return status;
}
