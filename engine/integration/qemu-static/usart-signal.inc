/* Transitional USART binding to the independent UART signal engine.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static uint64_t lq_uart_gcd(uint64_t a, uint64_t b)
{
    while (b) { uint64_t remainder = a % b; a = b; b = remainder; }
    return a;
}
static void lq_uart_trace_edge(void *opaque, LqTime at, bool level)
{
    FILE *file = opaque;
    fprintf(file, "{\"edge_ps\":%" PRId64 ",\"level\":%u}\n", at, (unsigned)level);
}
static int64_t lq_uart_interval(const STM32F2XXUsartState *s, unsigned half_bits)
{
    const char *mode = getenv("LASECSIMUL_LQEMU_UART");
    if (!mode || strcmp(mode, "rational")) return -1;
    uint64_t hz = s->clk ? clock_get_hz(s->clk) : 0;
    uint32_t brr = s->usart_brr & 0xffff;
    uint64_t units = (s->usart_cr1 & USART_CR1_OVER8) ? ((brr >> 4) << 3) | (brr & 7) : brr;
    if (!hz || !units) return 0;
    uint64_t numerator = units * (LQ_PS_PER_SECOND / 2);
    uint64_t divisor = lq_uart_gcd(numerator, hz);
    LqClock clock;
    LqTime end;
    if (!lq_clock_init_ratio(&clock, 0, numerator / divisor, hz / divisor) ||
        !lq_clock_edge(&clock, half_bits, &end)) abort();
    return end / 1000 + (end % 1000 != 0);
}
static bool lq_uart_tx(STM32F2XXUsartState *s, bool idle, uint32_t data,
                       int64_t start_ns, int64_t *end_ns)
{
    const char *mode = getenv("LASECSIMUL_LQEMU_UART");
    if (!mode || strcmp(mode, "rational")) return false;
    uint64_t hz = s->clk ? clock_get_hz(s->clk) : 0;
    uint32_t brr = s->usart_brr & 0xffff;
    uint64_t units = (s->usart_cr1 & USART_CR1_OVER8) ? ((brr >> 4) << 3) | (brr & 7) : brr;
    if (!hz || !units) { s->lq_signal_valid = false; return false; }
    /* Reduce the exact half-bit period before passing it to the bounded
     * rational clock. No integer-ns bit rounding and no floating point. */
    uint64_t numerator = units * (LQ_PS_PER_SECOND / 2);
    uint64_t divisor = lq_uart_gcd(numerator, hz);
    numerator /= divisor; hz /= divisor;
    if (start_ns < 0 || start_ns >= (LQ_TIME_NEVER - 1000) / 1000) abort();
    LqClock cursor;
    if (s->lq_signal_valid && s->lq_signal_clock.period_num == numerator &&
        s->lq_signal_clock.hz == hz &&
        (s->lq_signal_end_ps + 999) / 1000 == start_ns) {
        cursor = s->lq_signal_clock;
    } else if (!lq_clock_init_ratio(&cursor, start_ns * 1000, numerator, hz)) {
        /* An explicitly requested owned mode must not silently change back
         * to the legacy timing when its representation is unsupported. */
        fprintf(stderr, "[lqemu] UART rational period unsupported\n"); abort();
    }
    static const unsigned stops[] = {2, 1, 4, 3};
    unsigned word = (s->usart_cr1 & USART_CR1_M) ? 9 : 8;
    bool parity = (s->usart_cr1 & USART_CR1_PCE) != 0;
    LqUartFormat format = {word - parity,
        parity ? ((s->usart_cr1 & USART_CR1_PS) ? LQ_UART_ODD : LQ_UART_EVEN) : LQ_UART_NONE,
        stops[extract32(s->usart_cr2, 12, 2)], false};
    LqUartFrame frame;
    if (!lq_uart_frame_build(&frame, &cursor, data, format) || frame.end > LQ_TIME_NEVER - 1000) abort();
    s->lq_signal_clock = cursor;
    s->lq_signal_end_ps = frame.end;
    s->lq_signal_valid = true;
    *end_ns = (frame.end + 999) / 1000;
    const char *path = getenv("LASECSIMUL_LQEMU_UART_TRACE");
    if (path && *path) {
        FILE *file = fopen(path, "ab");
        if (!file) { perror("LQEMU UART trace"); abort(); }
        fprintf(file, "{\"uart\":\"%s\",\"idle\":%s,\"data\":%u,\"start_ps\":%" PRId64
            ",\"end_ps\":%" PRId64 ",\"deadline_ns\":%" PRId64
            ",\"half_period_num\":%" PRIu64 ",\"half_period_den\":%" PRIu64
            ",\"phase\":%" PRIu64 ",\"data_bits\":%u,\"parity\":%u,\"stop_half_bits\":%u}\n",
            DEVICE(s)->id ? DEVICE(s)->id : "usart", idle ? "true" : "false", frame.data,
            frame.start, frame.end, *end_ns, frame.origin.period_num, frame.origin.hz,
            frame.origin.phase, format.data_bits, (unsigned)format.parity, format.stop_half_bits);
        if (!idle) lq_uart_frame_edges(&frame, lq_uart_trace_edge, file);
        fclose(file);
    }
    return true;
}
