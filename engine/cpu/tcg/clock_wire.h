/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_TCG_CLOCK_WIRE_H
#define LQEMU_TCG_CLOCK_WIRE_H
#include <stddef.h>
#include "clock_capture.h"

#define LQ_TCG_CLOCK_WIRE_SIZE 128u

/* Fixed big-endian snapshot-v2 clock record. No native structure layout is
 * serialized. IEEE binary64 bits retain the legacy clock's fractional ns.
 * Both operations require an exact-size buffer, preserve output on refusal,
 * and perform no native clock access. They validate this record only, not a
 * complete snapshot or permission to change live clocks. */
int lq_tcg_clock_encode(const LqTcgClockSample *sample, void *buf, size_t size);
int lq_tcg_clock_decode(const void *buf, size_t size, LqTcgClockSample *sample);
#endif
