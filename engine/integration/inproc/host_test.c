/* P5 (docs/85): host de teste da DLL do QEMU em modo fibra, sem o Core. host_test <dll> <args do qemu...>
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

typedef int (*MainFn)(int, char **);
typedef void (*SetHostFn)(void *, void (*)(void *), void *);
typedef void *(*ArgFn)(void);
static HMODULE dll;
static int qargc; static char **qargv;
static HANDLE kicked;
static void wake(void *opaque) { (void)opaque; SetEvent(kicked); }
static DWORD WINAPI main_loop(void *p) { (void)p; return (DWORD)((MainFn)GetProcAddress(dll, "lqemu_main"))(qargc, qargv); }
static void WINAPI vcpu(void *arg) { ((void (*)(void *))GetProcAddress(dll, "lqemu_vcpu_main"))(arg); }

int main(int argc, char **argv)
{
    if (argc < 3) return 2;
    _putenv_s("LASECSIMUL_INPROC_FIBER", "1");
    dll = LoadLibraryA(argv[1]);
    if (!dll) { printf("LoadLibrary %lu\n", GetLastError()); return 1; }
    void (*set_fiber)(int) = (void (*)(int))(void *)GetProcAddress(dll, "lqemu_set_fiber");
    if (set_fiber) set_fiber(1); /* as bibliotecas novas: pela função, não pelo ambiente */
    qargc = argc - 1; qargv = argv + 1; qargv[0] = "qemu";
    kicked = CreateEventA(NULL, FALSE, FALSE, NULL);
    void *host = ConvertThreadToFiber(NULL);
    CreateThread(NULL, 0, main_loop, NULL, 0, NULL);
    ArgFn arg = (ArgFn)GetProcAddress(dll, "lqemu_vcpu_arg");
    void *cpu = NULL;
    for (int i = 0; i < 5000 && !(cpu = arg()); i++) Sleep(1);
    if (!cpu) { printf("sem vCPU\n"); return 1; }
    ((SetHostFn)GetProcAddress(dll, "lqemu_set_host"))(host, wake, NULL);
    void *fiber = CreateFiberEx(64 * 1024, 16 * 1024 * 1024, 0, vcpu, cpu);
    unsigned long long turns = 0;
    const DWORD until = GetTickCount() + 8000;
    while (GetTickCount() < until) {
        SwitchToFiber(fiber);  /* a vCPU roda até não ter o que fazer */
        turns++;
        WaitForSingleObject(kicked, 1);
    }
    printf("\n[host] %llu turnos em 8 s\n", turns);
    fflush(stdout);
    ExitProcess(0);
}
