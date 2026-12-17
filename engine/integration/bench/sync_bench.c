/*
 * P5a (docs/85, etapa 4): quanto custa uma troca de vez entre o Core e um MCU, em cada forma de integração. Uma "troca" é uma ida e
 * volta: um lado entrega o turno, o outro faz uma coisa mínima e devolve. Hoje o Core e o QEMU trocam o turno entre processos, por
 * memória compartilhada e Events do Windows (as campainhas do vNext-B).
 *
 *   sync_bench [voltas]        mede todas as formas e imprime µs por troca (mediana de 5 lotes)
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static volatile LONG64 ball; /* o turno: par = do Core, ímpar = do MCU */
static LONG64 rounds = 20000;

static double now_us(void)
{
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1e6 / (double)f.QuadPart;
}

static int cmp(const void *a, const void *b) { const double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }

/* --- 1. chamada direta: a "thread de simulação" executa o MCU ela mesma */
static volatile LONG64 sink;
static __declspec(noinline) void mcu_step(void) { sink++; }
static double direct(void)
{
    const double t = now_us();
    for (LONG64 i = 0; i < rounds; i++) mcu_step();
    return (now_us() - t) / (double)rounds;
}

/* --- 2. duas threads, girando no turno (espera ativa pura) */
static DWORD WINAPI spin_peer(void *arg)
{
    (void)arg;
    for (LONG64 i = 0; i < rounds; i++) {
        while ((ball & 1) == 0) YieldProcessor();
        InterlockedIncrement64(&ball);
    }
    return 0;
}
static double spin(void)
{
    ball = 0;
    HANDLE h = CreateThread(NULL, 0, spin_peer, NULL, 0, NULL);
    const double t = now_us();
    for (LONG64 i = 0; i < rounds; i++) {
        InterlockedIncrement64(&ball);
        while (ball & 1) YieldProcessor();
    }
    const double us = (now_us() - t) / (double)rounds;
    WaitForSingleObject(h, INFINITE);
    CloseHandle(h);
    return us;
}

/* --- 3. duas threads, Events do Windows (dorme e acorda a cada troca) */
static HANDLE to_mcu, to_core;
static DWORD WINAPI event_peer(void *arg)
{
    (void)arg;
    for (LONG64 i = 0; i < rounds; i++) {
        WaitForSingleObject(to_mcu, INFINITE);
        SetEvent(to_core);
    }
    return 0;
}
static double events(void)
{
    to_mcu = CreateEventA(NULL, FALSE, FALSE, NULL);
    to_core = CreateEventA(NULL, FALSE, FALSE, NULL);
    HANDLE h = CreateThread(NULL, 0, event_peer, NULL, 0, NULL);
    const double t = now_us();
    for (LONG64 i = 0; i < rounds; i++) {
        SetEvent(to_mcu);
        WaitForSingleObject(to_core, INFINITE);
    }
    const double us = (now_us() - t) / (double)rounds;
    WaitForSingleObject(h, INFINITE);
    CloseHandle(h);
    CloseHandle(to_mcu);
    CloseHandle(to_core);
    return us;
}

/* --- 4. duas threads, gira até 50 µs e depois dorme num endereço (WaitOnAddress), como o giro adaptativo */
static void wait_turn(LONG64 parity)
{
    const double until = now_us() + 50.0;
    while ((ball & 1) != parity) {
        if (now_us() > until) {
            LONG64 seen = ball;
            if ((seen & 1) != parity) WaitOnAddress(&ball, &seen, sizeof(seen), INFINITE);
        } else {
            YieldProcessor();
        }
    }
}
static DWORD WINAPI hybrid_peer(void *arg)
{
    (void)arg;
    for (LONG64 i = 0; i < rounds; i++) {
        wait_turn(1);
        InterlockedIncrement64(&ball);
        WakeByAddressSingle((void *)&ball);
    }
    return 0;
}
static double hybrid(void)
{
    ball = 0;
    HANDLE h = CreateThread(NULL, 0, hybrid_peer, NULL, 0, NULL);
    const double t = now_us();
    for (LONG64 i = 0; i < rounds; i++) {
        InterlockedIncrement64(&ball);
        WakeByAddressSingle((void *)&ball);
        wait_turn(0);
    }
    const double us = (now_us() - t) / (double)rounds;
    WaitForSingleObject(h, INFINITE);
    CloseHandle(h);
    return us;
}

/* --- 5. dois processos, Events com nome (as campainhas do vNext-B) */
static double processes(const char *self)
{
    char a[64], b[64], cmd[MAX_PATH + 160];
    snprintf(a, sizeof a, "Local\\lq-sync-a-%lu", GetCurrentProcessId());
    snprintf(b, sizeof b, "Local\\lq-sync-b-%lu", GetCurrentProcessId());
    HANDLE ea = CreateEventA(NULL, FALSE, FALSE, a), eb = CreateEventA(NULL, FALSE, FALSE, b);
    snprintf(cmd, sizeof cmd, "\"%s\" --peer %s %s %lld", self, a, b, (long long)rounds);
    STARTUPINFOA si = { sizeof si };
    PROCESS_INFORMATION pi;
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) return -1.0;
    SetEvent(ea); /* o primeiro só confirma que o outro lado está pronto */
    WaitForSingleObject(eb, INFINITE);
    const double t = now_us();
    for (LONG64 i = 0; i < rounds; i++) {
        SetEvent(ea);
        WaitForSingleObject(eb, INFINITE);
    }
    const double us = (now_us() - t) / (double)rounds;
    WaitForSingleObject(pi.hProcess, INFINITE);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(ea);
    CloseHandle(eb);
    return us;
}
/* --- 6. dois processos com memória compartilhada: o turno girando, por Events ou pelo alerta por ID de thread (o que o
 * WaitOnAddress usa por baixo), com ou sem os dois lados presos a núcleos. A pergunta: quanto custa a troca entre processos no
 * melhor caso, sem levar o QEMU para dentro do Core. */
typedef LONG (NTAPI *AlertFn)(HANDLE thread_id);
typedef LONG (NTAPI *WaitAlertFn)(volatile void *address, PLARGE_INTEGER timeout);
static AlertFn nt_alert;
static WaitAlertFn nt_wait_alert;
typedef struct { volatile LONG64 ball; volatile DWORD core_tid, peer_tid; volatile LONG alert_failed; } Shared;

static void pin(int cpu)
{
    if (cpu >= 0) SetThreadAffinityMask(GetCurrentThread(), (DWORD_PTR)1 << cpu);
}
static void resolve_alerts(void)
{
    HMODULE nt = GetModuleHandleA("ntdll.dll");
    nt_alert = (AlertFn)(void *)GetProcAddress(nt, "NtAlertThreadByThreadId");
    nt_wait_alert = (WaitAlertFn)(void *)GetProcAddress(nt, "NtWaitForAlertByThreadId");
}
/* um lado: espera a paridade dele, avança, acorda o outro */
static void turn(Shared *m, const char *mode, HANDLE mine, HANDLE other, DWORD other_tid, LONG64 parity)
{
    if (!strcmp(mode, "spin")) {
        while ((m->ball & 1) != parity) YieldProcessor();
        InterlockedIncrement64(&m->ball);
    } else if (!strcmp(mode, "alert")) {
        while ((m->ball & 1) != parity) nt_wait_alert(&m->ball, NULL);
        InterlockedIncrement64(&m->ball);
        if (nt_alert((HANDLE)(ULONG_PTR)other_tid) < 0) m->alert_failed = 1;
    } else {
        while ((m->ball & 1) != parity) WaitForSingleObject(mine, INFINITE);
        InterlockedIncrement64(&m->ball);
        SetEvent(other);
    }
}
static double processes2(const char *self, const char *mode, int core_cpu, int peer_cpu)
{
    char map[64], a[64], b[64], cmd[MAX_PATH + 200];
    static int serial;
    serial++;
    snprintf(map, sizeof map, "Local\\lq-sync-m-%lu-%d", GetCurrentProcessId(), serial);
    snprintf(a, sizeof a, "Local\\lq-sync-a-%lu-%d", GetCurrentProcessId(), serial);
    snprintf(b, sizeof b, "Local\\lq-sync-b-%lu-%d", GetCurrentProcessId(), serial);
    HANDLE hm = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 4096, map);
    Shared *m = (Shared *)MapViewOfFile(hm, FILE_MAP_ALL_ACCESS, 0, 0, 4096);
    HANDLE ea = CreateEventA(NULL, FALSE, FALSE, a), eb = CreateEventA(NULL, FALSE, FALSE, b);
    m->ball = 0;
    m->core_tid = GetCurrentThreadId();
    m->peer_tid = 0;
    m->alert_failed = 0;
    pin(core_cpu);
    snprintf(cmd, sizeof cmd, "\"%s\" --peer2 %s %s %s %s %lld %d", self, map, a, b, mode, (long long)rounds, peer_cpu);
    STARTUPINFOA si = { sizeof si };
    PROCESS_INFORMATION pi;
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) return -1.0;
    WaitForSingleObject(eb, INFINITE); /* pronto: o ID da thread dele está no mapa */
    const double t = now_us();
    for (LONG64 i = 0; i < rounds; i++) turn(m, mode, eb, ea, m->peer_tid, 0);
    const double us = (now_us() - t) / (double)rounds;
    WaitForSingleObject(pi.hProcess, INFINITE);
    const LONG failed = m->alert_failed;
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(ea);
    CloseHandle(eb);
    UnmapViewOfFile(m);
    CloseHandle(hm);
    pin(-1);
    SetThreadAffinityMask(GetCurrentThread(), ~(DWORD_PTR)0 >> (sizeof(DWORD_PTR) * 8 - 32));
    return failed ? -2.0 : us;
}
static int peer2(const char *map, const char *a, const char *b, const char *mode, LONG64 n, int cpu)
{
    HANDLE hm = OpenFileMappingA(FILE_MAP_ALL_ACCESS, FALSE, map);
    HANDLE ea = OpenEventA(EVENT_ALL_ACCESS, FALSE, a), eb = OpenEventA(EVENT_ALL_ACCESS, FALSE, b);
    if (!hm || !ea || !eb) return 1;
    Shared *m = (Shared *)MapViewOfFile(hm, FILE_MAP_ALL_ACCESS, 0, 0, 4096);
    pin(cpu);
    m->peer_tid = GetCurrentThreadId();
    SetEvent(eb);
    for (LONG64 i = 0; i < n; i++) turn(m, mode, ea, eb, m->core_tid, 1);
    return 0;
}

static int peer(const char *a, const char *b, LONG64 n)
{
    HANDLE ea = OpenEventA(EVENT_ALL_ACCESS, FALSE, a), eb = OpenEventA(EVENT_ALL_ACCESS, FALSE, b);
    if (!ea || !eb) return 1;
    for (LONG64 i = 0; i <= n; i++) {
        WaitForSingleObject(ea, INFINITE);
        SetEvent(eb);
    }
    return 0;
}

int main(int argc, char **argv)
{
    resolve_alerts();
    if (argc == 5 && !strcmp(argv[1], "--peer")) return peer(argv[2], argv[3], _atoi64(argv[4]));
    if (argc == 8 && !strcmp(argv[1], "--peer2")) return peer2(argv[2], argv[3], argv[4], argv[5], _atoi64(argv[6]), atoi(argv[7]));
    if (argc > 1) rounds = _atoi64(argv[1]);
    timeBeginPeriod(1);
    struct { const char *name; double (*run)(void); } forms[] = {
        { "chamada direta (biblioteca na thread de simulação)", direct },
        { "duas threads, girando", spin },
        { "duas threads, gira 50 us e dorme (WaitOnAddress)", hybrid },
        { "duas threads, Events", events },
    };
    for (size_t f = 0; f < sizeof forms / sizeof forms[0]; f++) {
        double v[5];
        for (int k = 0; k < 5; k++) v[k] = forms[f].run();
        qsort(v, 5, sizeof v[0], cmp);
        printf("%-52s %9.3f us por troca\n", forms[f].name, v[2]);
    }
    double v[5];
    for (int k = 0; k < 5; k++) v[k] = processes(argv[0]);
    qsort(v, 5, sizeof v[0], cmp);
    printf("%-52s %9.3f us por troca\n", "dois processos, Events com nome (vNext-B hoje)", v[2]);
    /* núcleos lógicos: 2 e 3 costumam ser o par de hyper-threading de um núcleo físico; 2 e 6, núcleos físicos diferentes */
    struct { const char *name, *mode; int core, peer; } cross[] = {
        { "dois processos, girando na memória compartilhada", "spin", -1, -1 },
        { "dois processos, Events, os dois no núcleo 2", "event", 2, 2 },
        { "dois processos, Events, núcleos 2 e 6", "event", 2, 6 },
        /* "alert" (NtAlertThreadByThreadId) não entra: o alerta não atravessa processos -- medido em 2026-12-17, o lado que
         * esperava nunca acordou. Ele só serve dentro de um processo (é o que o WaitOnAddress usa). */
    };
    for (size_t f = 0; f < sizeof cross / sizeof cross[0]; f++) {
        for (int k = 0; k < 5; k++) v[k] = processes2(argv[0], cross[f].mode, cross[f].core, cross[f].peer);
        qsort(v, 5, sizeof v[0], cmp);
        if (v[0] == -2.0) printf("%-52s  o alerta não atravessa processos\n", cross[f].name);
        else printf("%-52s %9.3f us por troca\n", cross[f].name, v[2]);
    }
    return 0;
}
