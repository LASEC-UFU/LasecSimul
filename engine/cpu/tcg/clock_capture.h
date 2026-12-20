/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_CLOCK_CAPTURE_H
#define LQEMU_TCG_CLOCK_CAPTURE_H
#include "qemu/typedefs.h"
#include "lqemu/time.h"

enum { LQ_TCG_CLOCK_LEGACY = 1, LQ_TCG_CLOCK_RATIONAL = 2 };
typedef struct LqTcgClockSample {
    uint32_t mode;
    int64_t bias_ns, reported_global_ns;
    double legacy_own_ns, legacy_global_ns, legacy_period_ps;
    LqClock own, global;
} LqTcgClockSample;

/* Exact mode-specific CPU/global clock sample on the native owner under BQL,
 * between prepared slices, without replay/speculation or unaccounted counters.
 * Legacy values exclude bias; rational values use the producer's effective
 * current rate normalization. No publication, advancing or clock joining.
 * Refusal preserves output. Caller owns CPU/module lifetime and excludes rate
 * writers. The accepted producer has eight private CPU clock slots; no fallback
 * to a global clock is accepted for an out-of-range CPU index.
 * This is not serialized snapshot metadata or a clock restore operation.
 */
int lq_tcg_clock_capture(CPUState *cpu, LqTcgClockSample *out);
#endif
