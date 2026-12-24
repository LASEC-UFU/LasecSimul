#include "CrashGuard.hpp"
#include <cstdio>

#if defined(_WIN32)
#include <windows.h>
#else
#include <array>
#include <csignal>
#include <cstring>
#endif

namespace lasecsimul::plugins {

#if defined(_WIN32) && defined(_MSC_VER)

static bool callGuardedWindows(const std::string& typeId, const std::function<void()>& fn) {
    __try {
        fn();
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        std::fprintf(stderr, "[CrashGuard] plugin '%s' raised SEH 0x%08lX — marcando faulted\n",
                     typeId.c_str(), static_cast<unsigned long>(GetExceptionCode()));
        return false;
    }
}

bool CrashGuard::call(const std::string& typeId, const std::function<void()>& fn) {
    return callGuardedWindows(typeId, fn);
}

#elif defined(_WIN32)
#if !defined(__MINGW32__) || !defined(__x86_64__)
#error Windows CrashGuard requires MSVC SEH or MinGW-w64 x64 SEH
#endif
namespace detail {
namespace {
thread_local unsigned long* currentCode=nullptr;
}
// The scope table references this symbol in assembler, invisible to LTO's
// C++ reference graph. Retain it even when no C++ call points to the filter.
extern "C" __attribute__((used,externally_visible)) int lasecsimul_seh_filter(EXCEPTION_POINTERS* info,void*) {
    if(info->ExceptionRecord->ExceptionCode==EXCEPTION_STACK_OVERFLOW)
        return EXCEPTION_CONTINUE_SEARCH;
    if(currentCode)*currentCode=info->ExceptionRecord->ExceptionCode;
    return EXCEPTION_EXECUTE_HANDLER;
}
// __try1/__except1 are provided by the installed MinGW-w64 excpt.h. Their
// x64 scope table belongs to this one non-inlined frame. Keep C++ cleanup and
// try/catch out of it. Volatile completion must survive the OS landing jump.
__attribute__((noinline,noclone)) bool callWindowsSeh(void (*invoke)(void*),void* context,unsigned long* code) {
    auto* previous=currentCode;currentCode=code;
    volatile bool completed=false;
    __try1(lasecsimul_seh_filter)
    __asm__ __volatile__("" ::: "memory");
    invoke(context);
    completed=true;
    __asm__ __volatile__("" ::: "memory");
    __except1
    __asm__ __volatile__("" ::: "memory"); // restoration must follow the landing label
    currentCode=previous;
    return completed;
}
}
bool CrashGuard::call(const std::string& typeId,const std::function<void()>& fn) {
    return call(typeId,[&fn]{fn();});
}
#else

namespace {

constexpr std::array<int, 4> kCrashSignals{SIGSEGV, SIGBUS, SIGFPE, SIGILL};
struct sigaction g_previousActions[kCrashSignals.size()];
thread_local detail::CrashFrame* g_currentFrame = nullptr;

void onCrashSignal(int signal, siginfo_t* info, void*) {
    // si_code <= 0: mandado por alguem (kill/raise), nao e' uma falha desta instrucao.
    if (g_currentFrame && info->si_code > 0) siglongjmp(g_currentFrame->env, signal);
    // Fora de um plugin: devolve o tratamento anterior. Ao retornar, a instrucao falha de novo, agora nele.
    for (size_t i = 0; i < kCrashSignals.size(); ++i)
        if (kCrashSignals[i] == signal) sigaction(signal, &g_previousActions[i], nullptr);
    if (info->si_code <= 0) raise(signal);
}

bool installCrashHandlers() {
    struct sigaction action {};
    action.sa_sigaction = &onCrashSignal;
    // NODEFER: o siglongjmp sai do tratador sem restaurar a mascara; o sinal nunca pode ficar bloqueado.
    action.sa_flags = SA_SIGINFO | SA_NODEFER;
    sigemptyset(&action.sa_mask);
    for (size_t i = 0; i < kCrashSignals.size(); ++i) sigaction(kCrashSignals[i], &action, &g_previousActions[i]);
    return true;
}

} // namespace

namespace detail {

CrashFrame::CrashFrame() noexcept : previous(g_currentFrame) {
    static const bool installed = installCrashHandlers();
    (void)installed;
    g_currentFrame = this;
}

CrashFrame::~CrashFrame() { g_currentFrame = previous; }

void reportCrash(const std::string& typeId, int signal) noexcept {
    if (signal == 0) {
        std::fprintf(stderr, "[CrashGuard] plugin '%s' deixou escapar uma excecao C++ — marcando faulted\n", typeId.c_str());
        return;
    }
    std::fprintf(stderr, "[CrashGuard] plugin '%s' caiu com o sinal %d (%s) — marcando faulted\n", typeId.c_str(),
                 signal, strsignal(signal));
}

} // namespace detail

bool CrashGuard::call(const std::string& typeId, const std::function<void()>& fn) {
    return call(typeId, [&fn] { fn(); });
}

#endif

} // namespace lasecsimul::plugins
