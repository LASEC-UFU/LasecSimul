#include "HostEvent.hpp"

#include <array>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <cstdint>
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>
#endif

namespace lasecsimul::mcu::qemu {

#ifdef _WIN32

static_assert(kMaxHostWaitEvents == MAXIMUM_WAIT_OBJECTS);

HostEvent createHostEvent(const std::string& windowsName) noexcept {
    if (windowsName.empty()) return CreateEventW(nullptr, TRUE, FALSE, nullptr);
    SetLastError(ERROR_SUCCESS);
    HANDLE event = CreateEventA(nullptr, TRUE, FALSE, windowsName.c_str());
    if (event && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(event);
        return kNoHostEvent;
    }
    return event;
}

void closeHostEvent(HostEvent& event) noexcept {
    if (event) CloseHandle(static_cast<HANDLE>(event));
    event = kNoHostEvent;
}

bool signalHostEvent(HostEvent event) noexcept {
    return event && SetEvent(static_cast<HANDLE>(event));
}

bool clearHostEvent(HostEvent event) noexcept {
    return event && ResetEvent(static_cast<HANDLE>(event));
}

HostWaitResult waitHostEvents(std::span<const HostEvent> events, std::chrono::milliseconds timeout) noexcept {
    using Status = HostWaitResult::Status;
    if (events.empty() || events.size() > kMaxHostWaitEvents) return {Status::Failed};
    const DWORD result = WaitForMultipleObjects(static_cast<DWORD>(events.size()), events.data(), FALSE,
                                                timeout.count() < 0 ? INFINITE : static_cast<DWORD>(timeout.count()));
    if (result == WAIT_TIMEOUT) return {Status::Timeout};
    if (result >= WAIT_OBJECT_0 + events.size()) return {Status::Failed};
    return {Status::Signaled, static_cast<size_t>(result - WAIT_OBJECT_0)};
}

unsigned long lastHostEventError() noexcept { return GetLastError(); }

#else

HostEvent createHostEvent(const std::string&) noexcept {
    return ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
}

void closeHostEvent(HostEvent& event) noexcept {
    if (event >= 0) ::close(event);
    event = kNoHostEvent;
}

bool signalHostEvent(HostEvent event) noexcept {
    if (event < 0) return false;
    const uint64_t one = 1;
    ssize_t written;
    do written = ::write(event, &one, sizeof(one));
    while (written < 0 && errno == EINTR);
    // EAGAIN: o contador saturou, ou seja, a campainha já está tocada.
    return written == static_cast<ssize_t>(sizeof(one)) || errno == EAGAIN;
}

bool clearHostEvent(HostEvent event) noexcept {
    if (event < 0) return false;
    uint64_t count = 0;
    ssize_t got;
    do got = ::read(event, &count, sizeof(count));
    while (got < 0 && errno == EINTR);
    return got == static_cast<ssize_t>(sizeof(count)) || errno == EAGAIN; // EAGAIN: já estava limpa
}

HostWaitResult waitHostEvents(std::span<const HostEvent> events, std::chrono::milliseconds timeout) noexcept {
    using Status = HostWaitResult::Status;
    if (events.empty() || events.size() > kMaxHostWaitEvents) return {Status::Failed};
    std::array<pollfd, kMaxHostWaitEvents> waits;
    for (size_t i = 0; i < events.size(); ++i) waits[i] = pollfd{events[i], POLLIN, 0};
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    for (;;) {
        int remainingMs = -1;
        if (timeout.count() >= 0) {
            const auto left = std::chrono::ceil<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
            remainingMs = left.count() > 0 ? static_cast<int>(left.count()) : 0;
        }
        const int ready = ::poll(waits.data(), static_cast<nfds_t>(events.size()), remainingMs);
        if (ready < 0 && errno == EINTR) continue;
        if (ready < 0) return {Status::Failed};
        if (ready == 0) return {Status::Timeout};
        for (size_t i = 0; i < events.size(); ++i) {
            if (waits[i].revents & POLLIN) return {Status::Signaled, i};
            if (waits[i].revents) {
                errno = EBADF;
                return {Status::Failed, i};
            }
        }
    }
}

unsigned long lastHostEventError() noexcept { return static_cast<unsigned long>(errno); }

#endif

} // namespace lasecsimul::mcu::qemu
