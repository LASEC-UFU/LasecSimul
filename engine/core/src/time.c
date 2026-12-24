/* Exact rational clock conversion without floating point or compiler-specific
 * 128-bit types. SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/time.h"
#include <stddef.h>

/* b, divisor <= 10^15: the remainder step always fits in uint64_t.
 * Normal runs use one multiply/divide. Long runs use binary long division. */
static bool muldiv(uint64_t a, uint64_t b, uint64_t divisor, uint64_t *q, uint64_t *r) {
    if (!b || a <= UINT64_MAX / b) {
        uint64_t product = a * b;
        *q = product / divisor;
        *r = product % divisor;
        return true;
    }
    uint64_t quotient = 0, remainder = 0;
    for (unsigned bit = 64; bit-- > 0;) {
        uint64_t step = remainder * 2 + ((a >> bit) & 1) * b;
        uint64_t extra = step / divisor;
        remainder = step % divisor;
        if (quotient > (UINT64_MAX - extra) / 2) return false;
        quotient = quotient * 2 + extra;
    }
    *q = quotient;
    *r = remainder;
    return true;
}
static bool valid(const LqClock *c) {
    return c && c->now_ps >= 0 && c->now_ps < LQ_TIME_NEVER && c->hz &&
           c->hz <= c->period_num && c->period_num <= UINT64_C(1000000000000000) && c->phase < c->hz;
}
bool lq_clock_init(LqClock *c, LqTime origin, uint64_t hz) {
    if (!hz || hz > LQ_PS_PER_SECOND) return false;
    return lq_clock_init_ratio(c, origin, LQ_PS_PER_SECOND, hz);
}
bool lq_clock_init_ratio(LqClock *c, LqTime origin, uint64_t numerator, uint64_t denominator) {
    if (!c || origin < 0 || origin == LQ_TIME_NEVER || !denominator || denominator > numerator ||
        numerator > UINT64_C(1000000000000000)) return false;
    c->now_ps = origin; c->hz = denominator; c->phase = 0; c->period_num = numerator;
    return true;
}
bool lq_clock_advance(LqClock *c, uint64_t cycles) {
    if (!valid(c)) return false;
    /* Edge queries frequently advance a private copy by zero cycles. Preserve
     * validation, fractional phase and the full state without any division. */
    if (!cycles) return true;
    uint64_t ps, phase;
    if (!muldiv(cycles, c->period_num, c->hz, &ps, &phase)) return false;
    phase += c->phase;
    if (phase >= c->hz) {
        if (ps == UINT64_MAX) return false;
        ++ps;
        phase -= c->hz;
    }
    if (ps >= (uint64_t)(LQ_TIME_NEVER - c->now_ps)) return false;
    c->now_ps += (LqTime)ps;
    c->phase = phase;
    return true;
}
bool lq_clock_edge(const LqClock *c, uint64_t cycles, LqTime *edge) {
    if (!c || !edge) return false;
    LqClock copy = *c;
    if (!lq_clock_advance(&copy, cycles) || (copy.phase && copy.now_ps == LQ_TIME_NEVER - 1)) return false;
    *edge = copy.now_ps + (copy.phase != 0);
    return true;
}
static uint64_t budget(const LqClock *c, LqTime deadline, int rounding) {
    if (!valid(c) || deadline <= c->now_ps || deadline == LQ_TIME_NEVER) return 0;
    uint64_t q, r;
    if (!muldiv((uint64_t)(deadline - c->now_ps), c->hz, c->period_num, &q, &r)) return 0;
    if (r < c->phase) {
        if (!q) return rounding > 0 ? 1 : 0;
        --q;
        r += c->period_num;
    }
    r -= c->phase;
    if (rounding < 0 && !r && q) return q - 1;
    return q + (rounding > 0 && r != 0);
}
uint64_t lq_clock_budget(const LqClock *c, LqTime deadline) { return budget(c, deadline, 0); }
uint64_t lq_clock_budget_before(const LqClock *c, LqTime deadline) { return budget(c, deadline, -1); }
uint64_t lq_clock_cycles_to(const LqClock *c, LqTime deadline) { return budget(c, deadline, 1); }
int lq_clock_compare(const LqClock *a, const LqClock *b) {
    if (!valid(a) || !valid(b)) return 0;
    if (a->now_ps != b->now_ps) return a->now_ps < b->now_ps ? -1 : 1;
    /* Equal units compare their numerators directly. Zero has no fractional
     * part in any denominator. Keep validation before both exact shortcuts. */
    if (a->hz == b->hz) return (a->phase > b->phase) - (a->phase < b->phase);
    if (!a->phase || !b->phase) return (a->phase != 0) - (b->phase != 0);
    uint64_t an = a->phase, ad = a->hz, bn = b->phase, bd = b->hz;
    int direction = 1;
    for (;;) {
        uint64_t aq = an / ad, bq = bn / bd, ar = an % ad, br = bn % bd;
        if (aq != bq) return aq < bq ? -direction : direction;
        if (!ar || !br) return ar == br ? 0 : !ar ? -direction : direction;
        an = ad; ad = ar; bn = bd; bd = br; direction = -direction;
    }
}
