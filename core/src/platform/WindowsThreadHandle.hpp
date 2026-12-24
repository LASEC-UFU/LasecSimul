// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <thread>
#include <type_traits>
#if defined(__MINGW32__)
#include <pthread.h>
#endif
namespace lasecsimul::platform {
// Borrowed handle; the joinable std::thread owns it. Never CloseHandle it.
// MSVC/Win32 gthreads supply HANDLE directly; winpthreads supplies an ID and
// requires its actual native-handle query. No integer-to-pointer type punning.
template<class Thread> HANDLE windowsThreadHandle(Thread& thread) {
    if constexpr(std::is_convertible_v<typename Thread::native_handle_type,HANDLE>)
        return thread.native_handle();
#if defined(__MINGW32__)
    else return pthread_gethandle(thread.native_handle());
#else
    else static_assert(std::is_convertible_v<typename Thread::native_handle_type,HANDLE>,
                       "unsupported Windows std::thread implementation");
#endif
}
}
#endif
