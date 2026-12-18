/* Signal/observer equivalence in virtual time. SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/uart.h"
#include "lqemu/events.h"
#include <stdio.h>
#include <string.h>

static unsigned failures;
#define CHECK(x) do { if (!(x)) { if (failures++ < 20) fprintf(stderr, "%d: %s\n", __LINE__, #x); } } while (0)
typedef struct Trace { LqTime at[16]; bool level[16]; size_t count; } Trace;
static void edge(void *opaque, LqTime at, bool level)
{
    Trace *trace = opaque;
    CHECK(trace->count < 16);
    if (trace->count < 16) {
        trace->at[trace->count] = at;
        trace->level[trace->count++] = level;
    }
}
/* Independent formula for the integral timestamps of half-bit edges. */
static LqTime boundary(uint64_t ticks, uint64_t rate)
{
    return (LqTime)((ticks * LQ_PS_PER_SECOND + rate - 1) / rate);
}
static void formats(void)
{
    unsigned frames = 0;
    for (unsigned width = 5; width <= 9; ++width)
    for (unsigned parity = 0; parity < 3; ++parity)
    for (unsigned stops = 1; stops <= 4; ++stops)
    for (unsigned inverted = 0; inverted < 2; ++inverted)
    for (unsigned data = 0; data < (1u << width); ++data) {
        LqClock cursor;
        CHECK(lq_clock_init(&cursor, 0, 230400));
        LqUartFormat format = {width, (LqUartParity)parity, stops, inverted != 0};
        LqUartFrame frame;
        CHECK(lq_uart_frame_build(&frame, &cursor, (uint16_t)(data | 0xfe00), format));
        CHECK(frame.data == data);
        unsigned slots = 1 + width + (parity != 0);
        CHECK(frame.start == 0 && frame.end == boundary(slots * 2 + stops, 230400));
        bool idle = inverted == 0;
        CHECK(lq_uart_frame_level(&frame, -1) == idle);
        CHECK(lq_uart_frame_level(&frame, frame.end) == idle);
        CHECK(lq_uart_frame_level(&frame, frame.end + 1) == idle);
        CHECK(lq_uart_frame_level(&frame, 0) != idle);
        unsigned ones = 0;
        for (unsigned i = 0; i < width; ++i) {
            LqTime at = boundary((i + 1) * 2, 230400);
            bool bit = ((data >> i) & 1u) != 0;
            CHECK(lq_uart_frame_level(&frame, at) == (bit != (inverted != 0)));
            if (bit) ++ones;
        }
        if (parity) {
            bool wire = lq_uart_frame_level(&frame, boundary((width + 1) * 2, 230400));
            unsigned parity_bit = wire != (inverted != 0);
            CHECK(((ones + parity_bit) % 2) == (unsigned)(parity == LQ_UART_ODD));
        }
        CHECK(lq_uart_frame_level(&frame, boundary(slots * 2, 230400)) == idle);
        Trace trace = {0};
        LqClock saved = cursor;
        size_t count = lq_uart_frame_edges(&frame, edge, &trace);
        CHECK(count == trace.count && count == lq_uart_frame_edges(&frame, NULL, NULL));
        CHECK(trace.at[0] == 0 && trace.level[0] != idle && trace.level[count - 1] == idle);
        bool previous = idle;
        for (size_t i = 0; i < count; ++i) {
            CHECK(trace.level[i] != previous);
            CHECK(lq_uart_frame_level(&frame, trace.at[i]) == trace.level[i]);
            if (trace.at[i]) CHECK(lq_uart_frame_level(&frame, trace.at[i] - 1) == previous);
            if (i) CHECK(trace.at[i] > trace.at[i - 1]);
            previous = trace.level[i];
        }
        CHECK(memcmp(&saved, &cursor, sizeof(cursor)) == 0);
        ++frames;
    }
    printf("UART configurations/data: %u frames\n", frames);
}
typedef struct Completion { unsigned calls; LqTime at; } Completion;
static void complete(LqEvents *queue, LqEvent *event, void *opaque)
{
    Completion *done = opaque;
    (void)event;
    ++done->calls;
    done->at = queue->now;
}
static void instrument(void)
{
    LqClock quiet, observed;
    CHECK(lq_clock_init(&quiet, 0, 230400));
    observed = quiet;
    LqUartFormat format = {8, LQ_UART_NONE, 2, false};
    /* An observer adds edge events to the same queue as TX completion. It must
     * not alter the completion instant or the next frame's fractional phase. */
    for (unsigned data = 0; data < 256; ++data) {
        LqUartFrame a, b;
        CHECK(lq_uart_frame_build(&a, &quiet, (uint16_t)data, format));
        CHECK(lq_uart_frame_build(&b, &observed, (uint16_t)data, format));
        CHECK(a.start == b.start && a.end == b.end && a.data == b.data);
        LqEvents q[2]; LqEvent *storage[2][16]; LqEvent done[2], edges[16];
        Completion completions[2] = {{0}};
        Trace trace = {0};
        size_t count = lq_uart_frame_edges(&b, edge, &trace);
        Completion transitions = {0};
        for (unsigned mode = 0; mode < 2; ++mode) {
            CHECK(lq_events_init(&q[mode], storage[mode], 16, a.start));
            lq_event_init(&done[mode], complete, &completions[mode]);
            CHECK(lq_events_schedule(&q[mode], &done[mode], a.end, 1) == LQ_EVENT_OK);
        }
        for (size_t i = 0; i < count; ++i) {
            CHECK(lq_uart_frame_level(&b, trace.at[i]) == trace.level[i]);
            CHECK(lq_uart_frame_level(&b, trace.at[i] - 1) != trace.level[i]);
            lq_event_init(&edges[i], complete, &transitions);
            CHECK(lq_events_schedule(&q[1], &edges[i], trace.at[i], 0) == LQ_EVENT_OK);
        }
        size_t fired;
        CHECK(lq_events_run(&q[0], a.end, 16, &fired) == LQ_EVENT_OK && fired == 1);
        CHECK(lq_events_run(&q[1], b.end, 16, &fired) == LQ_EVENT_OK && fired == count + 1);
        CHECK(completions[0].calls == 1 && completions[1].calls == 1 &&
              completions[0].at == completions[1].at && completions[0].at == a.end);
        CHECK(transitions.calls == count && lq_clock_compare(&quiet, &observed) == 0);
    }
    /* 100k contiguous 8N1 frames at a non-integral ps period: no per-frame
     * rounding drift. Also compare a batch advance with incremental framing. */
    CHECK(lq_clock_init(&quiet, 0, 230400));
    observed = quiet;
    LqUartFrame frame;
    for (unsigned i = 0; i < 100000; ++i)
        CHECK(lq_uart_frame_build(&frame, &quiet, (uint16_t)i, format));
    CHECK(frame.end == boundary(UINT64_C(2000000), 230400));
    CHECK(lq_clock_advance(&observed, 2000000));
    CHECK(lq_clock_compare(&quiet, &observed) == 0);
    /* A non-zero origin and arbitrary divider ratio also retain phase. */
    CHECK(lq_clock_init_ratio(&quiet, 123, UINT64_C(1000000000000) * 7, 84000000));
    observed = quiet;
    format.stop_half_bits = 3;
    for (unsigned i = 0; i < 1000; ++i) CHECK(lq_uart_frame_build(&frame, &quiet, 0x55, format));
    CHECK(lq_clock_advance(&observed, 21000) && lq_clock_compare(&quiet, &observed) == 0);
}
static void errors(void)
{
    LqUartFormat format = {8, LQ_UART_NONE, 2, false};
    LqClock cursor, saved;
    LqUartFrame frame, original;
    memset(&frame, 0x5a, sizeof(frame)); original = frame;
    CHECK(lq_clock_init(&cursor, 0, 230400)); saved = cursor;
    CHECK(!lq_uart_frame_build(NULL, &cursor, 0, format));
    CHECK(!lq_uart_frame_build(&frame, NULL, 0, format));
    format.data_bits = 10;
    CHECK(!lq_uart_frame_build(&frame, &cursor, 0, format));
    format.data_bits = 4;
    CHECK(!lq_uart_frame_build(&frame, &cursor, 0, format));
    format.data_bits = 8; format.stop_half_bits = 0;
    CHECK(!lq_uart_frame_build(&frame, &cursor, 0, format));
    format.stop_half_bits = 5;
    CHECK(!lq_uart_frame_build(&frame, &cursor, 0, format));
    format.stop_half_bits = 2; format.parity = (LqUartParity)99;
    CHECK(!lq_uart_frame_build(&frame, &cursor, 0, format));
    CHECK(memcmp(&cursor, &saved, sizeof(cursor)) == 0 && memcmp(&frame, &original, sizeof(frame)) == 0);
    format.parity = LQ_UART_NONE;
    CHECK(lq_clock_init(&cursor, LQ_TIME_NEVER - 10, 1)); saved = cursor;
    CHECK(!lq_uart_frame_build(&frame, &cursor, 0, format));
    CHECK(memcmp(&cursor, &saved, sizeof(cursor)) == 0 && memcmp(&frame, &original, sizeof(frame)) == 0);
    cursor = (LqClock){0}; saved = cursor;
    CHECK(!lq_uart_frame_build(&frame, &cursor, 0, format));
    CHECK(memcmp(&cursor, &saved, sizeof(cursor)) == 0 && memcmp(&frame, &original, sizeof(frame)) == 0);
}
int main(void)
{
    formats(); instrument(); errors();
    printf("UART signal: %u failures\n", failures);
    return failures != 0;
}
