/* Compact UART waveform in virtual time. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_UART_H
#define LQEMU_UART_H
#include "lqemu/time.h"
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef enum LqUartParity { LQ_UART_NONE, LQ_UART_EVEN, LQ_UART_ODD } LqUartParity;
typedef struct LqUartFormat {
    unsigned data_bits; /* 5..9, least significant bit first */
    LqUartParity parity;
    unsigned stop_half_bits; /* 1..4: 0.5, 1, 1.5 or 2 stop bits */
    bool inverted;
} LqUartFormat;
/* Immutable after build. No host time, allocation, callback or event per bit.
 * The origin preserves the fractional phase of the transmitting clock. */
typedef struct LqUartFrame {
    LqClock origin;
    LqTime start, end; /* ceil of exact boundaries, in virtual picoseconds */
    uint16_t data, bits;
    unsigned slots; /* start + data + optional parity, before stop */
    LqUartFormat format;
} LqUartFrame;
typedef void (*LqUartEdge)(void *opaque, LqTime at, bool level);

/* Cursor ticks are HALF bits: for baud B, initialize with frequency 2*B, or
 * an exact rational half-bit period derived from the peripheral clock.
 * Success advances cursor through the entire frame, retaining phase between
 * contiguous frames. Failure changes neither cursor nor frame. Observing a
 * built frame never modifies the cursor, so instrumentation cannot change TX.
 * Data above the configured width is discarded. */
bool lq_uart_frame_build(LqUartFrame *, LqClock *cursor, uint16_t data, LqUartFormat);
/* Outside [start,end), returns the idle line level. */
bool lq_uart_frame_level(const LqUartFrame *, LqTime at);
/* Emit changes from the idle level in chronological order, including the start
 * edge and return to idle at the stop bit. Equal neighboring bits emit no edge.
 * No edge is needed at end (line is already idle). NULL callback just counts.
 * No events are scheduled internally; a consumer chooses how to materialize. */
size_t lq_uart_frame_edges(const LqUartFrame *, LqUartEdge, void *opaque);
#ifdef __cplusplus
}
#endif
#endif
