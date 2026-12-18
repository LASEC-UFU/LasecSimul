/* Opt-in delivery trace, no changes to the UART model or transport.
 * SPDX-License-Identifier: GPL-3.0-or-later */
static void lq_trace_uart_rx(uint8_t byte, uint8_t uart)
{
    static bool checked;
    static FILE *file;
    if (!checked) {
        const char *path = getenv("LASECSIMUL_RX_TRACE");
        checked = true;
        if (path && *path) file = fopen(path, "w");
    }
    if (file) fprintf(file, "%" PRIi64 " %" PRIi64 " %u %02x\n",
                      qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL), icount_get_raw(), uart, byte);
}
