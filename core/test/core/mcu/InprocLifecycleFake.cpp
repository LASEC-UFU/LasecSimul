/* Controlled DLL entry/TLS shutdown for QemuProcessManagerTest.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <atomic>
#include <exception>
#include <string>

namespace {
std::atomic<bool> shutdownRequested{false};
std::atomic<bool> stopRequested{false}, workRequested{false}, workDone{false}, ioDone{false}, detached{false};
std::atomic<bool> protocol{false};
#ifdef INPROC_QUIESCENT_PROTOCOL_TEST
std::atomic<bool> quiescent{false};
#endif
void *hostFiber = nullptr;
DWORD ownerThread = 0;
struct ThreadCleanup {
    HANDLE entered, release, completed;
    ThreadCleanup() {
        char prefix[128];
        const DWORD size = GetEnvironmentVariableA("LASECSIMUL_INPROC_TEST_EVENTS", prefix, sizeof(prefix));
        if (!size || size >= sizeof(prefix)) std::terminate();
        entered = OpenEventA(EVENT_MODIFY_STATE, FALSE, (std::string(prefix)+"-entered").c_str());
        release = OpenEventA(SYNCHRONIZE, FALSE, (std::string(prefix)+"-release").c_str());
        completed = OpenEventA(EVENT_MODIFY_STATE, FALSE, (std::string(prefix)+"-completed").c_str());
        if (!entered || !release || !completed) std::terminate();
    }
    ~ThreadCleanup() {
        SetEvent(entered);
        if (WaitForSingleObject(release, INFINITE) != WAIT_OBJECT_0) std::terminate();
        SetEvent(completed);
        CloseHandle(entered); CloseHandle(release); CloseHandle(completed);
    }
};
}

extern "C" {
__declspec(dllexport) int lqemu_main(int, char**) {
    // Both old and new hosts see the same pending I/O request. The test must
    // not make an old host's request disappear merely because it lacks ABI 2.
    protocol.store(GetEnvironmentVariableA("LASECSIMUL_INPROC_TEST_PROTOCOL", nullptr, 0) != 0);
    thread_local ThreadCleanup cleanup;
    (void)cleanup;
    while (!shutdownRequested.load()) Sleep(1);
    if (protocol) {
        char prefix[128];
        if (!GetEnvironmentVariableA("LASECSIMUL_INPROC_TEST_EVENTS", prefix, sizeof(prefix))) std::terminate();
        workRequested.store(true);
        HANDLE requested = OpenEventA(EVENT_MODIFY_STATE, FALSE, (std::string(prefix)+"-io-requested").c_str());
        if (!requested) std::terminate();
        SetEvent(requested); CloseHandle(requested);
        while (!workDone.load()) Sleep(1);
        HANDLE release = OpenEventA(SYNCHRONIZE, FALSE, (std::string(prefix)+"-io-release").c_str());
        if (!release || WaitForSingleObject(release, INFINITE) != WAIT_OBJECT_0) std::terminate();
        CloseHandle(release);
        ioDone.store(true);
        while (!detached.load()) Sleep(1);
    }
    return 0;
}
__declspec(dllexport) void lqemu_shutdown() { shutdownRequested.store(true); }
__declspec(dllexport) void lqemu_set_fiber(int) {}
__declspec(dllexport) unsigned lqemu_abi() { return 1; }
__declspec(dllexport) unsigned lqemu_stop_protocol() {
    protocol = GetEnvironmentVariableA("LASECSIMUL_INPROC_TEST_PROTOCOL", nullptr, 0) != 0;
    return protocol ? 2 : 0;
}
#ifdef INPROC_QUIESCENT_PROTOCOL_TEST
__declspec(dllexport) unsigned lqemu_stop_protocol_ex(unsigned supported) {
    protocol = GetEnvironmentVariableA("LASECSIMUL_INPROC_TEST_PROTOCOL", nullptr, 0) != 0;
    return protocol && supported >= 3 ? 3 : 0;
}
__declspec(dllexport) unsigned lqemu_vcpu_quiescent() { return quiescent.load() ? 1u : 0u; }
#endif
__declspec(dllexport) void lqemu_vcpu_prepare_stop() { stopRequested.store(true); }
__declspec(dllexport) void lqemu_set_host(void *host, void (*wake)(void*), void* opaque) {
    hostFiber = host; ownerThread = GetCurrentThreadId();
    char prefix[128];
    if (GetEnvironmentVariableA("LASECSIMUL_INPROC_TEST_EVENTS", prefix, sizeof(prefix))) {
        HANDLE mapping=OpenFileMappingA(FILE_MAP_WRITE,FALSE,(std::string(prefix)+"-callback").c_str());
        if (mapping) {
            auto* callback=static_cast<void**>(MapViewOfFile(mapping,FILE_MAP_WRITE,0,0,2*sizeof(void*)));
            if (!callback) std::terminate();
            callback[0]=reinterpret_cast<void*>(wake);callback[1]=opaque;
            UnmapViewOfFile(callback);CloseHandle(mapping);
        }
    }
}
__declspec(dllexport) void* lqemu_vcpu_arg() { return protocol ? &stopRequested : nullptr; }
__declspec(dllexport) void lqemu_vcpu_main(void*) {
    if (!protocol || GetCurrentThreadId() != ownerThread) std::terminate();
#ifdef INPROC_QUIESCENT_PROTOCOL_TEST
    char prefix[128];
    if (!GetEnvironmentVariableA("LASECSIMUL_INPROC_TEST_EVENTS", prefix, sizeof(prefix))) std::terminate();
    HANDLE pending=OpenEventA(EVENT_MODIFY_STATE,FALSE,(std::string(prefix)+"-owner-pending").c_str());
    HANDLE release=OpenEventA(SYNCHRONIZE,FALSE,(std::string(prefix)+"-owner-release").c_str());
    if (!pending || !release) std::terminate();
    SetEvent(pending);
    while (WaitForSingleObject(release,0)!=WAIT_OBJECT_0) SwitchToFiber(hostFiber);
    CloseHandle(pending);CloseHandle(release);quiescent.store(true);
#endif
    while (!ioDone.load()) {
        if (stopRequested.load() && workRequested.load() && !workDone.load()) {
            if (GetCurrentThreadId() != ownerThread) std::terminate();
            char prefix[128];
            if (!GetEnvironmentVariableA("LASECSIMUL_INPROC_TEST_EVENTS", prefix, sizeof(prefix))) std::terminate();
            HANDLE event = OpenEventA(EVENT_MODIFY_STATE, FALSE, (std::string(prefix)+"-owner-work").c_str());
            if (!event) std::terminate();
            SetEvent(event); CloseHandle(event);
            workDone.store(true);
        }
        SwitchToFiber(hostFiber);
    }
    detached.store(true);
}
}
