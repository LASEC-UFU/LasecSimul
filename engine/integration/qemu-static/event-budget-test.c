/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "event_budget.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static uint64_t old_limit(const LqClock *clock)
{
    LqTime edge;
    uint64_t n = lq_clock_budget(clock, LQ_TIME_NEVER - 1);
    if (n && !lq_clock_edge(clock, n, &edge)) --n;
    return n;
}
int main(void)
{
    LqClock c;
    uint64_t candidate;
    while (scanf("%" SCNd64 " %" SCNu64 " %" SCNu64 " %" SCNu64 " %" SCNu64,
                 &c.now_ps, &c.period_num, &c.hz, &c.phase, &candidate) == 5) {
        LqClock before = c;
        uint64_t a = old_limit(&c), b = lq_tcg_event_time_budget(&c, candidate);
        if (memcmp(&before, &c, sizeof(c))) return 2;
        printf("%" PRIu64 " %u %" PRIu64 " %u\n", candidate < a ? candidate : a,
               a != 0, candidate < b ? candidate : b, b != 0);
    }
    if (!lq_clock_init(&c, 123456789, 168000000)) return 3;
    volatile uint64_t checksum = 0;
    clock_t begin = clock();
    for (unsigned i = 0; i < 200000; ++i) checksum += old_limit(&c) != 0;
    double slow = (double)(clock() - begin) / CLOCKS_PER_SEC;
    begin = clock();
    for (unsigned i = 0; i < 200000; ++i) checksum += lq_tcg_event_time_budget(&c, 16) != 0;
    double fast = (double)(clock() - begin) / CLOCKS_PER_SEC;
    fprintf(stderr, "budget benchmark old=%.6f fast=%.6f checksum=%" PRIu64 "\n", slow, fast, checksum);
    return checksum == 400000 ? 0 : 4;
}
