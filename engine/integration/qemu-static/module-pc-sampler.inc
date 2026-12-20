/* Test-only Windows owner-thread PC sampling. No hooks in the normal DLL.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#if !defined(_WIN32) || !defined(__x86_64__)
#error This diagnostic requires Windows x64
#endif
static struct {
    HANDLE owner, worker;
    LONG stop;
    uint64_t pc[16384];
    unsigned count, errors;
} pc_sample;
int lq_tcg_module_exec(CPUState *);
bool lq_tcg_module_stop(void);

static DWORD WINAPI pc_sample_worker(void *opaque)
{
    while (!InterlockedCompareExchange(&pc_sample.stop, 0, 0)) {
        Sleep(1);
        if (InterlockedCompareExchange(&pc_sample.stop, 0, 0)) break;
        CONTEXT context = {.ContextFlags = CONTEXT_CONTROL};
        if (SuspendThread(pc_sample.owner) == (DWORD)-1) {++pc_sample.errors;break;}
        BOOL got = GetThreadContext(pc_sample.owner, &context);
        /* Resume even after a context-read failure. Never call QEMU, allocate,
         * log, take BQL, or acquire another lock while the owner is suspended. */
        if (ResumeThread(pc_sample.owner) == (DWORD)-1) {++pc_sample.errors;break;}
        if (!got) {++pc_sample.errors;continue;}
        if (pc_sample.count < G_N_ELEMENTS(pc_sample.pc)) pc_sample.pc[pc_sample.count++] = context.Rip;
    }
    return 0;
}
static void pc_sample_start(void)
{
    if (pc_sample.worker) return;
    pc_sample.owner = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT,
                                FALSE, GetCurrentThreadId());
    g_assert(pc_sample.owner);
    pc_sample.worker = CreateThread(NULL, 0, pc_sample_worker, NULL, 0, NULL);
    g_assert(pc_sample.worker);
}
static int pc_sample_compare(const void *a, const void *b)
{
    uint64_t av = *(const uint64_t *)a, bv = *(const uint64_t *)b;
    return (av > bv) - (av < bv);
}
static void pc_sample_finish(void)
{
    if (!pc_sample.worker) return;
    InterlockedExchange(&pc_sample.stop, 1);
    g_assert(WaitForSingleObject(pc_sample.worker, 5000) == WAIT_OBJECT_0);
    CloseHandle(pc_sample.worker);CloseHandle(pc_sample.owner);
    pc_sample.worker = pc_sample.owner = NULL;
    qsort(pc_sample.pc, pc_sample.count, sizeof(pc_sample.pc[0]), pc_sample_compare);
    module_log("[LQEMU_PC_SAMPLE] total=%u errors=%u\n", pc_sample.count, pc_sample.errors);
    for (unsigned i = 0; i < pc_sample.count;) {
        unsigned end = i + 1;
        while (end < pc_sample.count && pc_sample.pc[end] == pc_sample.pc[i]) ++end;
        HMODULE image = NULL;
        char path[MAX_PATH] = "unmapped";
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                              (LPCSTR)(uintptr_t)pc_sample.pc[i], &image)) {
            GetModuleFileNameA(image, path, sizeof(path));
        }
        const char *name = strrchr(path, '\\');name = name ? name + 1 : path;
        module_log("[LQEMU_PC] image=%s base=%" PRIx64 " pc=%" PRIx64 " count=%u\n",
            name, (uint64_t)(uintptr_t)image, pc_sample.pc[i], end - i);
        i = end;
    }
}
int lq_tcg_module_exec(CPUState *cpu)
{
    pc_sample_start();
    return lq_sampled_module_exec(cpu);
}
bool lq_tcg_module_stop(void)
{
    bool stopped = lq_sampled_module_stop();
    if (stopped) pc_sample_finish();
    return stopped;
}
