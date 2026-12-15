#include "QemuProcessManager.hpp"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace lasecsimul::mcu::qemu {

std::chrono::milliseconds handshakeTimeout() {
    const char* configured = std::getenv("LASECSIMUL_QEMU_HANDSHAKE_TIMEOUT_MS");
    const long long milliseconds = configured && *configured ? std::atoll(configured) : 30000;
    return std::chrono::milliseconds(std::clamp(milliseconds, 1000LL, 600000LL));
}

namespace {

#if defined(_WIN32)
std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (size <= 0) throw std::runtime_error("Invalid UTF-8 in QEMU command line");
    // `size` includes the trailing NUL because the input length is -1. Reserving `size - 1`
    // and still asking MultiByteToWideChar to write `size` wchar_t values used to overwrite one
    // wchar_t past std::wstring's writable range. On Windows that corrupted the heap immediately
    // before CreateProcessW and surfaced as 0xC0000005 after loading firmware from paths containing
    // spaces/non-ASCII characters. Keep the terminator in a temporary buffer, then remove it.
    std::wstring out(static_cast<size_t>(size), L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.c_str(), -1, out.data(), size) != size) {
        throw std::runtime_error("Invalid UTF-8 in QEMU command line");
    }
    out.pop_back();
    return out;
}

std::wstring quoteWindowsArg(const std::string& arg) {
    std::wstring w = widen(arg);
    if (w.find_first_of(L" \t\"") == std::wstring::npos) return w;
    std::wstring out = L"\"";
    size_t backslashes = 0;
    for (wchar_t ch : w) {
        if (ch == L'\\') {
            ++backslashes;
        } else if (ch == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(ch);
            backslashes = 0;
        } else {
            out.append(backslashes, L'\\');
            backslashes = 0;
            out.push_back(ch);
        }
    }
    out.append(backslashes * 2, L'\\');
    out.push_back(L'"');
    return out;
}

std::wstring buildCommandLine(const QemuLaunchSpec& spec) {
    std::wstring command = quoteWindowsArg(spec.binary);
    for (const std::string& arg : spec.args) {
        command.push_back(L' ');
        command += quoteWindowsArg(arg);
    }
    return command;
}

std::vector<wchar_t> buildLaunchEnvironment(const QemuLaunchSpec& spec) {
    std::vector<std::wstring> entries;
    LPWCH raw = GetEnvironmentStringsW();
    if (raw) {
        for (const wchar_t* p = raw; *p; p += wcslen(p) + 1) {
            std::wstring e(p);
            if (e.rfind(L"LASECSIMUL_SESSION_EXECUTION_ID=", 0) == 0 ||
                e.rfind(L"LASECSIMUL_RUNTIME_INSTANCE_ID=", 0) == 0 ||
                e.rfind(L"LASECSIMUL_LAUNCH_GENERATION=", 0) == 0) continue;
            entries.push_back(std::move(e));
        }
        FreeEnvironmentStringsW(raw);
    }
    // A zeroed identity is the explicit legacy/standalone launch form.  Do not
    // serialize it as managed metadata (session and generation zero are invalid
    // and would make QEMU reject otherwise-valid standalone tests).
    if (spec.runtimeIdentity.sessionExecutionId != 0 ||
        spec.runtimeIdentity.runtimeInstanceId != 0 ||
        spec.runtimeIdentity.launchGeneration != 0) {
        entries.push_back(L"LASECSIMUL_SESSION_EXECUTION_ID=" + std::to_wstring(spec.runtimeIdentity.sessionExecutionId));
        entries.push_back(L"LASECSIMUL_RUNTIME_INSTANCE_ID=" + std::to_wstring(spec.runtimeIdentity.runtimeInstanceId));
        entries.push_back(L"LASECSIMUL_LAUNCH_GENERATION=" + std::to_wstring(spec.runtimeIdentity.launchGeneration));
    }
    for (const auto& [key, value] : spec.environment) {
        entries.push_back(std::wstring(key.begin(), key.end()) + L"=" +
                          std::wstring(value.begin(), value.end()));
    }
    std::vector<wchar_t> block;
    for (const auto& e : entries) { block.insert(block.end(), e.begin(), e.end()); block.push_back(L'\0'); }
    block.push_back(L'\0');
    return block;
}
#else
/** Pipe cujas pontas não passam para nenhum outro processo que o Core crie ao mesmo tempo. */
bool openPrivatePipe(int (&ends)[2]) {
#ifdef __linux__
    return ::pipe2(ends, O_CLOEXEC) == 0;
#else
    if (::pipe(ends) != 0) return false;
    for (const int fd : ends) ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    return true;
#endif
}

void closeDescriptor(int& fd) {
    if (fd >= 0) ::close(fd);
    fd = -1;
}

/** O ambiente do Core com a identidade do runtime e as variáveis do lançamento (mesma regra do
 * Windows: identidade zerada é lançamento avulso e não vira metadado). */
std::vector<std::string> buildLaunchEnvironment(const QemuLaunchSpec& spec, int lifeline) {
    std::vector<std::pair<std::string, std::string>> overrides;
    const RuntimeLaunchIdentity& identity = spec.runtimeIdentity;
    if (identity.sessionExecutionId != 0 || identity.runtimeInstanceId != 0 || identity.launchGeneration != 0) {
        overrides.emplace_back("LASECSIMUL_SESSION_EXECUTION_ID", std::to_string(identity.sessionExecutionId));
        overrides.emplace_back("LASECSIMUL_RUNTIME_INSTANCE_ID", std::to_string(identity.runtimeInstanceId));
        overrides.emplace_back("LASECSIMUL_LAUNCH_GENERATION", std::to_string(identity.launchGeneration));
    }
    overrides.emplace_back("LASECSIMUL_CORE_LIFELINE", "fd:" + std::to_string(lifeline));
    overrides.insert(overrides.end(), spec.environment.begin(), spec.environment.end());

    std::vector<std::string> entries;
    for (char** entry = environ; entry && *entry; ++entry) {
        const std::string_view text(*entry);
        const std::string_view name = text.substr(0, text.find('='));
        if (name == "LASECSIMUL_SESSION_EXECUTION_ID" || name == "LASECSIMUL_RUNTIME_INSTANCE_ID" ||
            name == "LASECSIMUL_LAUNCH_GENERATION") continue;
        const bool overridden = std::any_of(overrides.begin(), overrides.end(),
                                            [&](const auto& item) { return item.first == name; });
        if (!overridden) entries.emplace_back(text);
    }
    for (const auto& [name, value] : overrides) entries.push_back(name + "=" + value);
    return entries;
}

std::vector<char*> pointersTo(std::vector<std::string>& strings) {
    std::vector<char*> pointers;
    pointers.reserve(strings.size() + 1);
    for (std::string& text : strings) pointers.push_back(text.data());
    pointers.push_back(nullptr);
    return pointers;
}
#endif

} // namespace

class QemuProcessManager::Impl {
public:
    ~Impl() { kill(); }

    void start(const QemuLaunchSpec& spec) {
        if (spec.binary.empty()) throw std::runtime_error("QEMU binary path is empty");
        if (isRunning()) throw std::runtime_error("QEMU process is already running");
        clearProcessState();

        if (!spec.diagnostics.empty()) appendLog(spec.diagnostics.data(), spec.diagnostics.size());
        {
            std::ostringstream argvLog;
            argvLog << "[LasecSimul] final argv:" << spec.binary;
            for (const auto& arg : spec.args) argvLog << " [" << arg << "]";
            argvLog << "\n";
            const std::string text = argvLog.str();
            appendLog(text.data(), text.size());
        }

#if defined(_WIN32)
        HANDLE readPipe = nullptr;
        HANDLE writePipe = nullptr;
        SECURITY_ATTRIBUTES sa{};
        sa.nLength = sizeof(sa);
        sa.bInheritHandle = TRUE;
        if (!CreatePipe(&readPipe, &writePipe, &sa, 0)) throw std::runtime_error("Failed to create QEMU log pipe");
        SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);

        STARTUPINFOEXW siex{};
        siex.StartupInfo.cb = sizeof(siex);
        siex.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        siex.StartupInfo.hStdOutput = writePipe;
        siex.StartupInfo.hStdError = writePipe;
        siex.StartupInfo.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

        // E123 (EVIDENCE.md, 2026-09-05): root cause of TEARDOWN_HANG/E104, reproduced and proven
        // via [TEARDOWN_TRACE] instrumentation -- CreateProcessW's plain bInheritHandles=TRUE (as
        // used here before this fix) inherits EVERY currently-open inheritable handle in this
        // process into the new child, not just writePipe/hStdInput. Under
        // LASECSIMUL_SCALE_PARALLEL_START=1 (the declared production topology), multiple sessions'
        // start() calls run concurrently on different threads; if session B's CreateProcessW
        // executes during the brief window between session A's own CreateProcessW and session A's
        // CloseHandle(writePipe) below, session B's QEMU child inherits a stray copy of session A's
        // pipe write end. Session A's own reader thread (readPipeLoop()'s blocking ReadFile()) then
        // never observes EOF -- the pipe's last writer is session B's still-running QEMU, not
        // session A's -- so QemuProcessManager::joinReader()'s m_reader.join() (no timeout) blocks
        // until session B's QEMU also exits, which under a sequential per-session teardown loop can
        // be indefinitely long. Proven directly: [TEARDOWN_TRACE] showed
        // qemuprocessmanager_joinreader_begin with no matching _end for the full 15s defensive
        // timeout, every other stage (Scheduler::stop's join, VnextBWaitDispatcher::unregister)
        // completing in ~1ms.
        //
        // Fix: PROC_THREAD_ATTRIBUTE_HANDLE_LIST makes ONLY the handles named here inheritable by
        // THIS child, regardless of what else happens to be open (and inheritable) in the parent at
        // the exact moment of this CreateProcessW call -- the race is eliminated structurally, not
        // narrowed by serializing process creation. This is the Windows-documented fix for exactly
        // this handle-leak class (see "Silently fixing an old and very deep bug", the pattern
        // GetStdHandle/CreatePipe-based child process launchers are expected to use since Vista).
        std::vector<HANDLE> inheritedHandles;
        inheritedHandles.push_back(writePipe);
        if (siex.StartupInfo.hStdInput && siex.StartupInfo.hStdInput != INVALID_HANDLE_VALUE) {
            inheritedHandles.push_back(siex.StartupInfo.hStdInput);
        }
        SIZE_T attributeListSize = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeListSize);
        std::vector<uint8_t> attributeListBuffer(attributeListSize);
        auto* attributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributeListBuffer.data());
        const bool attributeListReady = attributeListSize > 0 &&
            InitializeProcThreadAttributeList(attributeList, 1, 0, &attributeListSize) &&
            UpdateProcThreadAttribute(attributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                       inheritedHandles.data(),
                                       inheritedHandles.size() * sizeof(HANDLE), nullptr, nullptr);
        if (attributeListReady) {
            siex.lpAttributeList = attributeList;
        } else {
            // Should not happen on any real Windows target (these APIs exist since Vista, no
            // special privileges needed) -- traced rather than silently falling back to the
            // pre-fix racy behavior unnoticed, per this task's own "prove, don't assume" standard.
            std::fprintf(stderr,
                "[QemuProcessManager] AVISO: PROC_THREAD_ATTRIBUTE_HANDLE_LIST indisponivel; "
                "voltando ao lancamento sem lista de heranca explicita (risco de handle vazado "
                "entre sessoes concorrentes, ver E123).\n");
        }

        std::wstring commandLine = buildCommandLine(spec);
        std::vector<wchar_t> environmentBlock = buildLaunchEnvironment(spec);
        const DWORD creationFlags = CREATE_NO_WINDOW | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT |
            (attributeListReady ? EXTENDED_STARTUPINFO_PRESENT : 0);
        const BOOL created = CreateProcessW(nullptr, commandLine.data(), nullptr, nullptr, TRUE,
                            creationFlags, environmentBlock.data(), nullptr,
                            &siex.StartupInfo, &m_processInfo);
        if (attributeListReady) DeleteProcThreadAttributeList(attributeList);
        if (!created) {
            CloseHandle(readPipe);
            CloseHandle(writePipe);
            throw std::runtime_error("Failed to start QEMU process: " + spec.binary);
        }
        // Keep QEMU tied to the Core lifetime even if the Core is terminated before C++ destructors
        // run. This also prevents stale QEMU instances from locking merged.bin across F5 sessions.
        m_job = CreateJobObjectW(nullptr, nullptr);
        if (m_job) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
            limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            if (!SetInformationJobObject(
                    m_job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) ||
                !AssignProcessToJobObject(m_job, m_processInfo.hProcess)) {
                CloseHandle(m_job);
                m_job = nullptr;
                std::fprintf(stderr,
                    "[QemuProcessManager] AVISO: nao foi possivel vincular QEMU ao Job Object; "
                    "encerramento forcado do Core pode deixar processo orfao.\n");
            }
        }
        if (ResumeThread(m_processInfo.hThread) == static_cast<DWORD>(-1)) {
            TerminateProcess(m_processInfo.hProcess, 1);
            CloseHandle(readPipe);
            CloseHandle(writePipe);
            closeProcessHandles();
            throw std::runtime_error("Failed to resume QEMU process: " + spec.binary);
        }
        CloseHandle(writePipe);
        m_running = true;
        m_reader = std::thread([this, readPipe] { readPipeLoop(readPipe); });
#else
        int pipes[2];
        if (!openPrivatePipe(pipes)) throw std::runtime_error("Failed to create QEMU log pipe");
        // O QEMU vigia a outra ponta deste pipe: se o Core sumir, mesmo morto à força, o pipe fecha e
        // o QEMU sai (no Windows o Job Object faz isso).
        int lifeline[2];
        if (!openPrivatePipe(lifeline)) {
            ::close(pipes[0]);
            ::close(pipes[1]);
            throw std::runtime_error("Failed to create QEMU lifeline pipe");
        }

        // Tudo o que aloca memória fica antes do fork(): no filho de um processo com várias threads,
        // até o exec só valem chamadas async-signal-safe.
        std::vector<std::string> arguments{spec.binary};
        arguments.insert(arguments.end(), spec.args.begin(), spec.args.end());
        std::vector<std::string> environment = buildLaunchEnvironment(spec, lifeline[0]);
        const std::vector<char*> argv = pointersTo(arguments);
        std::vector<char*> envp = pointersTo(environment);
        std::vector<int> inherited = spec.inheritedDescriptors;
        inherited.push_back(lifeline[0]);

        const pid_t pid = ::fork();
        if (pid == 0) {
            ::dup2(pipes[1], STDOUT_FILENO);
            ::dup2(pipes[1], STDERR_FILENO);
#if defined(__linux__) && defined(SYS_close_range)
            ::syscall(SYS_close_range, 3u, ~0u, 4u /* CLOSE_RANGE_CLOEXEC */);
#endif
            for (const int fd : inherited) ::fcntl(fd, F_SETFD, 0);
            sigset_t none;
            ::sigemptyset(&none);
            ::sigprocmask(SIG_SETMASK, &none, nullptr);
            environ = envp.data();
            ::execvp(argv[0], argv.data());
            static constexpr char message[] = "[LasecSimul] could not execute QEMU\n";
            [[maybe_unused]] const ssize_t ignored = ::write(STDERR_FILENO, message, sizeof(message) - 1);
            ::_exit(127);
        }

        ::close(pipes[1]);
        ::close(lifeline[0]);
        if (pid < 0) {
            ::close(pipes[0]);
            ::close(lifeline[1]);
            throw std::runtime_error("Failed to fork QEMU process");
        }
        {
            std::lock_guard<std::mutex> lock(m_processMutex);
            m_pid = pid;
            m_lifeline = lifeline[1];
        }
        m_running = true;
        m_reader = std::thread([this, fd = pipes[0]] { readPipeLoop(fd); });
#endif
    }

    bool stop(std::chrono::milliseconds timeout) {
        if (!isRunning()) {
            joinReader();
            return true;
        }
#if defined(_WIN32)
        const DWORD waitMs = static_cast<DWORD>(timeout.count());
        const bool exitedGracefully =
            WaitForSingleObject(m_processInfo.hProcess, waitMs) == WAIT_OBJECT_0;
        if (exitedGracefully) {
            reapProcess();
            return true;
        }
        TerminateProcess(m_processInfo.hProcess, 1);
        reapProcess();
        return false;
#else
        sendSignal(SIGTERM);
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < deadline) {
            if (!isRunning()) {
                joinReader();
                return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        kill();
        return false;
#endif
    }

    void kill() {
        if (!isRunning()) {
            joinReader();
            clearProcessState();
            return;
        }
#if defined(_WIN32)
        TerminateProcess(m_processInfo.hProcess, 1);
        reapProcess();
#else
        sendSignal(SIGKILL);
        collectExit(/*wait=*/true);
        joinReader();
#endif
    }

    bool isRunning() const {
#if defined(_WIN32)
        if (!m_running || !m_processInfo.hProcess) return false;
        const DWORD state = WaitForSingleObject(m_processInfo.hProcess, 0);
        if (state != WAIT_TIMEOUT) {
            DWORD exitCode = STILL_ACTIVE;
            if (GetExitCodeProcess(m_processInfo.hProcess, &exitCode)) {
                std::ostringstream status;
                status << "[LasecSimul] QEMU terminated: wait=" << state
                       << " exit=0x" << std::hex << exitCode << "\n";
                const std::string text = status.str();
                const_cast<Impl*>(this)->appendLog(text.data(), text.size());
            }
        }
        return state == WAIT_TIMEOUT;
#else
        // kill(pid, 0) não serve: um filho morto que ninguém colheu ainda "existe" para ele.
        return m_running && !const_cast<Impl*>(this)->collectExit(/*wait=*/false);
#endif
    }

    uint64_t processId() const {
#if defined(_WIN32)
        return m_processInfo.dwProcessId;
#else
        std::lock_guard<std::mutex> lock(m_processMutex);
        return m_pid > 0 ? static_cast<uint64_t>(m_pid) : 0;
#endif
    }

    std::string logs() const {
        std::lock_guard<std::mutex> lock(m_logMutex);
        return m_logs.str();
    }

private:
#if defined(_WIN32)
    void readPipeLoop(HANDLE pipe) {
        char buffer[512];
        DWORD read = 0;
        while (ReadFile(pipe, buffer, sizeof(buffer), &read, nullptr) && read > 0) appendLog(buffer, read);
        CloseHandle(pipe);
    }

    /** Achado ao vivo 2026-07-26 (.spec 32.5.4/32.5.5): este wait era INFINITE. Um
     * qemu-system-xtensa.exe que ja recebeu TerminateProcess() mas nao morre (SO/driver segurando o
     * processo vivo no nivel de kernel -- raro, mas um espécime orfao sobreviveu ~4h/~8h de CPU
     * acumulada) travava este método pra sempre, e com ele qualquer chamador (stop()/kill() da
     * McuComponent, e por cima session_restart_stress_test inteiro, que nunca chegava a imprimir
     * nem o dump de qemuLogs() do ciclo). kProcessReapTimeout limita a espera; se o processo ainda
     * não morreu depois dela, abandona a limpeza (handles e thread leitor ficam para trás de
     * propósito) em vez de bloquear o chamador indefinidamente -- o processo já pathological vira
     * um órfão real, mas o harness recupera o controle e pode seguir para o próximo ciclo. */
    static constexpr std::chrono::milliseconds kProcessReapTimeout{3000};

    void reapProcess() {
        if (m_processInfo.hProcess) {
            const DWORD waited = WaitForSingleObject(
                m_processInfo.hProcess, static_cast<DWORD>(kProcessReapTimeout.count()));
            if (waited != WAIT_OBJECT_0) {
                // Closing a kill-on-close Job Object is a second, kernel-enforced termination path.
                // It remains effective when ordinary TerminateProcess did not complete promptly.
                if (m_job) {
                    CloseHandle(m_job);
                    m_job = nullptr;
                }
                TerminateProcess(m_processInfo.hProcess, 1);
                if (WaitForSingleObject(m_processInfo.hProcess, 1000) == WAIT_OBJECT_0) {
                    m_running = false;
                    joinReader();
                    closeProcessHandles();
                    return;
                }
                std::fprintf(stderr,
                    "[QemuProcessManager] AVISO: processo QEMU nao terminou %lldms apos "
                    "TerminateProcess; abandonando limpeza para nao travar o chamador (processo "
                    "orfao remanescente).\n",
                    static_cast<long long>(kProcessReapTimeout.count()));
                m_running = false;
                if (m_reader.joinable()) m_reader.detach();
                m_processInfo = {};
                return;
            }
        }
        m_running = false;
        joinReader();
        closeProcessHandles();
    }
#else
    void sendSignal(int signal) {
        std::lock_guard<std::mutex> lock(m_processMutex);
        if (m_pid > 0) ::kill(m_pid, signal); // ainda não colhido, então o pid é mesmo o nosso filho
    }

    /** Verdadeiro se o processo já terminou (e foi colhido aqui ou antes). */
    bool collectExit(bool wait) {
        std::lock_guard<std::mutex> lock(m_processMutex);
        if (m_pid <= 0) return true;
        int status = 0;
        pid_t result;
        do result = ::waitpid(m_pid, &status, wait ? 0 : WNOHANG);
        while (result < 0 && errno == EINTR);
        if (result == 0) return false;
        std::ostringstream report;
        report << "[LasecSimul] QEMU terminated: ";
        if (result < 0) report << "waitpid errno=" << errno;
        else if (WIFSIGNALED(status)) report << "signal=" << WTERMSIG(status);
        else report << "exit=" << WEXITSTATUS(status);
        report << "\n";
        const std::string text = report.str();
        appendLog(text.data(), text.size());
        m_pid = -1;
        m_running = false;
        closeDescriptor(m_lifeline);
        return true;
    }

    void readPipeLoop(int fd) {
        char buffer[512];
        ssize_t read = 0;
        while ((read = ::read(fd, buffer, sizeof(buffer))) > 0 || (read < 0 && errno == EINTR)) {
            if (read > 0) appendLog(buffer, static_cast<size_t>(read));
        }
        ::close(fd);
    }
#endif

    /** Sem limite, `m_logs` cresceria sem parar por toda a sessão de simulação (achado de auditoria
     * 2026-07-08) -- `logs()` é sondado a cada ~500ms enquanto o monitor serial estiver aberto
     * (`mcuCommands.ts::pollLogs`) e SEMPRE retorna o buffer INTEIRO (só o delta é usado do lado da
     * Extension), então memória do Core E dados trafegados na IPC cresciam ambos sem limite (O(n²)
     * ao longo de uma sessão longa). `kMaxLogBytes` limita memória; a histerese (corta pra METADE
     * do teto, não só até o teto) evita re-cortar a cada `appendLog` individual uma vez que o limite
     * é cruzado -- só corta de novo depois de outro kMaxLogBytes/2 de crescimento. Não implementado
     * (fora de escopo desta correção): protocolo de IPC "desde o offset X" pra nunca retransmitir o
     * que já foi lido -- mudança de protocolo maior, o cap de memória já resolve o crescimento
     * ilimitado, que era a parte mais grave do achado. */
    void appendLog(const char* data, size_t len) {
        std::lock_guard<std::mutex> lock(m_logMutex);
        m_logs.write(data, static_cast<std::streamsize>(len));
        m_logBytes += len;
        if (m_logBytes > kMaxLogBytes) trimLogsLocked();
    }

    void trimLogsLocked() {
        const std::string full = m_logs.str();
        const size_t keep = kMaxLogBytes / 2;
        const std::string tail = full.size() > keep ? full.substr(full.size() - keep) : full;
        m_logs.str({});
        m_logs.clear();
        m_logs << tail;
        m_logBytes = tail.size();
    }

    void joinReader() {
        if (!m_reader.joinable()) return;
        // E123 Phase 1 (EVIDENCE.md, 2026-09-05): diagnostic only, no behavior change -- pinpoints
        // whether the reader thread's blocking ReadFile() (readPipeLoop()) is the exact site
        // TEARDOWN_HANG blocks on. Working hypothesis: CreatePipe()'s write end is inheritable
        // (needed so THIS child can write to it) but nothing prevents a CONCURRENT
        // CreateProcessW() for a DIFFERENT session (LASECSIMUL_SCALE_PARALLEL_START=1 launches all
        // N sessions from separate threads) from inheriting the same still-open handle before this
        // session's own CloseHandle(writePipe) runs -- if that happens, ReadFile() here never sees
        // EOF until every process holding a stray copy of the handle also exits, which under a
        // sequential per-session teardown loop can be long after this specific stop() call's own
        // reasonable bound.
        m_reader.join();
    }

    void clearProcessState() {
        closeProcessHandles();
        {
            std::lock_guard<std::mutex> lock(m_logMutex);
            m_logs.str({});
            m_logs.clear();
            m_logBytes = 0;
        }
        m_running = false;
#if defined(_WIN32)
        m_processInfo = {};
#else
        std::lock_guard<std::mutex> lock(m_processMutex);
        m_pid = -1;
        closeDescriptor(m_lifeline);
#endif
    }

    void closeProcessHandles() {
#if defined(_WIN32)
        if (m_processInfo.hThread) {
            CloseHandle(m_processInfo.hThread);
            m_processInfo.hThread = nullptr;
        }
        if (m_processInfo.hProcess) {
            CloseHandle(m_processInfo.hProcess);
            m_processInfo.hProcess = nullptr;
        }
        if (m_job) {
            CloseHandle(m_job);
            m_job = nullptr;
        }
#endif
    }

    static constexpr size_t kMaxLogBytes = 1u << 20; // 1 MiB -- ver comentário de appendLog()

    std::atomic<bool> m_running{false};
    mutable std::mutex m_logMutex;
    std::ostringstream m_logs;
    size_t m_logBytes = 0;
    std::thread m_reader;
#if defined(_WIN32)
    PROCESS_INFORMATION m_processInfo{};
    HANDLE m_job = nullptr;
#else
    mutable std::mutex m_processMutex;
    pid_t m_pid = -1;
    int m_lifeline = -1;
#endif
};

QemuProcessManager::QemuProcessManager() : m_impl(std::make_unique<Impl>()) {}
QemuProcessManager::~QemuProcessManager() = default;

void QemuProcessManager::start(const QemuLaunchSpec& spec) { m_impl->start(spec); }
bool QemuProcessManager::stop(std::chrono::milliseconds timeout) { return m_impl->stop(timeout); }
void QemuProcessManager::kill() { m_impl->kill(); }
bool QemuProcessManager::isRunning() const { return m_impl->isRunning(); }
uint64_t QemuProcessManager::processId() const { return m_impl->processId(); }
std::string QemuProcessManager::logs() const { return m_impl->logs(); }

} // namespace lasecsimul::mcu::qemu
