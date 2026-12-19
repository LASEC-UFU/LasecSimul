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
    thread_local ThreadCleanup cleanup;
    (void)cleanup;
    while (!shutdownRequested.load()) Sleep(1);
    return 0;
}
__declspec(dllexport) void lqemu_shutdown() { shutdownRequested.store(true); }
__declspec(dllexport) void lqemu_set_fiber(int) {}
__declspec(dllexport) unsigned lqemu_abi() { return 1; }
__declspec(dllexport) void lqemu_set_host(void*, void (*)(void*), void*) {}
__declspec(dllexport) void* lqemu_vcpu_arg() { return nullptr; }
__declspec(dllexport) void lqemu_vcpu_main(void*) {}
}
