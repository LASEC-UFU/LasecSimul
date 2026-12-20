/* Host-owned callback destination. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#ifdef _WIN32
#include <windows.h>
#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <vector>

namespace lasecsimul::mcu::qemu {
class InprocWakeTarget {
public:
    using Clock = std::chrono::steady_clock;
    ~InprocWakeTarget() { closeUntil(Clock::now()); }
    void setEvent(HANDLE event) {
        std::lock_guard<std::timed_mutex> lock(m_mutex);
        if (m_closing.load(std::memory_order_acquire)) {
            if (event) CloseHandle(event);
            return;
        }
        closeEvent();
        m_event = event;
    }
    void signal() {
        if (m_closing.load(std::memory_order_acquire)) return;
        std::lock_guard<std::timed_mutex> lock(m_mutex);
        if (!m_closing.load(std::memory_order_acquire) && m_event) SetEvent(m_event);
        // A timed-out closer leaves the handle with the admitted callback.
        if (m_closing.load(std::memory_order_acquire)) closeEvent();
    }
    bool closeUntil(Clock::time_point deadline) {
        m_closing.store(true, std::memory_order_release);
        std::unique_lock<std::timed_mutex> lock(m_mutex, std::defer_lock);
        if (!lock.try_lock_until(deadline)) return false;
        closeEvent();
        return true;
    }
    // The legacy DLL remains loaded and may retain its opaque callback forever.
    // Keep this closed destination valid without retaining session state or an
    // event handle. Reclamation requires a future proven producer/module drain.
    static void retainForLoadedModule(const std::shared_ptr<InprocWakeTarget>& target) {
        struct Retained { std::mutex mutex; std::vector<std::shared_ptr<InprocWakeTarget>> targets; };
        static auto* retained = new Retained;
        std::lock_guard<std::mutex> lock(retained->mutex);
        retained->targets.push_back(target);
    }
private:
    void closeEvent() { if (m_event) { CloseHandle(m_event); m_event = nullptr; } }
    std::atomic<bool> m_closing{false};
    std::timed_mutex m_mutex;
    HANDLE m_event = nullptr;
};
}
#endif
