/* Exact accumulation of peripheral input cycles at integer Core nanoseconds.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TICK_CLOCK_H
#define LQEMU_TICK_CLOCK_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct LqTickClock {
    uint64_t now_ns,rate_num,rate_den,phase_num,phase_den;
} LqTickClock;
/* Rate is a reduced rational in Hz. Partial INPUT CYCLES survive rate changes.
 * No floating point/128-bit extensions. Numeric domain: rate numerator and
 * nanosecond divisor <=10^15, common phase denominator <=10^15. */
bool lq_tick_clock_init(LqTickClock *,uint64_t origin_ns,uint64_t rate_num,uint64_t rate_den);
bool lq_tick_clock_advance(LqTickClock *,uint64_t now_ns,uint64_t *cycles);
/* Materializes old-rate input cycles through now_ns, then sets the new rate. */
bool lq_tick_clock_rate(LqTickClock *,uint64_t now_ns,uint64_t rate_num,uint64_t rate_den,uint64_t *cycles);
/* First integer ns at/after the given number of future input cycles.
 * Failures preserve state and outputs; UINT64_MAX is reserved for no event. */
bool lq_tick_clock_deadline(const LqTickClock *,uint64_t cycles,uint64_t *at_ns);
#ifdef __cplusplus
}
#endif
#endif
