/* Opt-in clock-warp diagnostics. SPDX-License-Identifier: GPL-3.0-or-later */
static void lq_trace_warp(int64_t deadline)
{
    static FILE *file;
    static bool checked;
    if (!checked) {
        const char *path = getenv("LASECSIMUL_RX_TRACE");
        checked = true;
        if (path && *path) {
            char name[4096];
            snprintf(name, sizeof(name), "%s.warp-%lu", path, (unsigned long)getpid());
            file = fopen(name, "w");
        }
    }
    if (file) {
        fprintf(file, "now=%" PRIi64 " delta=%" PRIi64 " raw=%" PRIi64,
                icount_get(), deadline, icount_get_raw());
        CPUState *cpu;
        CPU_FOREACH(cpu) {
            fprintf(file, " cpu=%d stopped=%d halted=%d stop=%d running=%d",
                    cpu->cpu_index, cpu->stopped, cpu->halted, cpu->stop, cpu->running);
        }
        fputc('\n', file);
        fflush(file);
    }
}
