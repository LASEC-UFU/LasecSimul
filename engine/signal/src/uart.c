/* Independent UART signal representation. SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/uart.h"

bool lq_uart_frame_build(LqUartFrame *frame, LqClock *cursor, uint16_t data, LqUartFormat format)
{
    if (!frame || !cursor || format.data_bits < 5 || format.data_bits > 9 ||
        (format.parity != LQ_UART_NONE && format.parity != LQ_UART_EVEN && format.parity != LQ_UART_ODD) ||
        format.stop_half_bits < 1 || format.stop_half_bits > 4) return false;
    LqUartFrame candidate = {0};
    candidate.origin = *cursor;
    candidate.format = format;
    candidate.data = data & ((1u << format.data_bits) - 1u);
    candidate.bits = (uint16_t)(candidate.data << 1); /* slot zero is start */
    candidate.slots = 1 + format.data_bits;
    if (format.parity != LQ_UART_NONE) {
        unsigned parity = format.parity == LQ_UART_ODD;
        for (unsigned i = 0; i < format.data_bits; ++i) parity ^= (candidate.data >> i) & 1u;
        candidate.bits |= (uint16_t)(parity << candidate.slots++);
    }
    uint64_t ticks = candidate.slots * 2u + format.stop_half_bits;
    LqClock next = *cursor;
    if (!lq_clock_edge(cursor, 0, &candidate.start) ||
        !lq_clock_edge(cursor, ticks, &candidate.end) || !lq_clock_advance(&next, ticks)) return false;
    *frame = candidate;
    *cursor = next;
    return true;
}
bool lq_uart_frame_level(const LqUartFrame *frame, LqTime at)
{
    bool idle = !frame->format.inverted;
    if (at < frame->start || at >= frame->end) return idle;
    uint64_t slot = lq_clock_budget(&frame->origin, at) / 2;
    bool bit = slot >= frame->slots || ((frame->bits >> slot) & 1u) != 0;
    return bit != frame->format.inverted;
}
size_t lq_uart_frame_edges(const LqUartFrame *frame, LqUartEdge emit, void *opaque)
{
    bool previous = !frame->format.inverted;
    size_t count = 0;
    for (unsigned slot = 0; slot <= frame->slots; ++slot) {
        bool bit = slot == frame->slots || ((frame->bits >> slot) & 1u) != 0;
        bool level = bit != frame->format.inverted;
        if (level != previous) {
            LqTime at;
            if (!lq_clock_edge(&frame->origin, slot * 2u, &at)) return count;
            if (emit) emit(opaque, at, level);
            ++count;
            previous = level;
        }
    }
    return count;
}
