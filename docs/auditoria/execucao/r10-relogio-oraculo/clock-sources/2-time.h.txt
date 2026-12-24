/* Integer virtual time. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TIME_H
#define LQEMU_TIME_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef int64_t LqTime; /* picoseconds; nonnegative, INT64_MAX reserved */
#define LQ_TIME_NEVER INT64_MAX
#define LQ_PS_PER_SECOND UINT64_C(1000000000000)
typedef struct LqClock {
    LqTime now_ps;
    uint64_t hz; /* rate denominator; physical Hz for lq_clock_init() */
    uint64_t phase; /* fractional picosecond: phase / hz, always < 1 ps */
    uint64_t period_num; /* cycle period is period_num / hz picoseconds */
} LqClock;

/* A rebase is an explicit new clock origin, e.g. an RCC change at an event.
 * It resets fractional phase. Frequencies 1 Hz..1 THz. Failures never mutate. */
bool lq_clock_init(LqClock *, LqTime origin_ps, uint64_t hz);
/* General rate, including time dilation: period = numerator/denominator ps.
 * Each component <= 10^15; period >= 1 ps. Rebase discards sub-ps phase. */
bool lq_clock_init_ratio(LqClock *, LqTime origin_ps, uint64_t numerator, uint64_t denominator);
bool lq_clock_advance(LqClock *, uint64_t cycles);
/* First integer ps at or after the edge; never schedules a clock edge early. */
bool lq_clock_edge(const LqClock *, uint64_t cycles, LqTime *edge_ps);
/* Largest whole-cycle budget that fits before an integer deadline. */
uint64_t lq_clock_budget(const LqClock *, LqTime deadline_ps);
/* Variants for boundary sampling and QEMU's instruction-atomic timer dispatch. */
uint64_t lq_clock_budget_before(const LqClock *, LqTime deadline_ps);
uint64_t lq_clock_cycles_to(const LqClock *, LqTime deadline_ps);
/* Chronological comparison of initialized clocks, including their sub-ps phase. */
int lq_clock_compare(const LqClock *, const LqClock *);
#ifdef __cplusplus
}
#endif
#endif
