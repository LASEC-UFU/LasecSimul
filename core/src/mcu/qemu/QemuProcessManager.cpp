#include "QemuProcessManager.hpp"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#include "InprocWakeTarget.hpp"
#include "platform/WindowsThreadHandle.hpp"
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

// LQEMU P5: o QEMU dentro deste processo lê o ambiente do processo, onde QemuProcessManager::Inproc põe as variáveis dele. Elas não
// são de um QEMU em processo separado aberto depois.
std::mutex g_inprocKeysMutex;
std::vector<std::wstring> g_inprocKeys;

std::vector<wchar_t> buildLaunchEnvironment(const QemuLaunchSpec& spec) {
    std::vector<std::wstring> entries;
    std::vector<std::wstring> skipped;
    {
        std::lock_guard<std::mutex> guard(g_inprocKeysMutex);
        skipped = g_inprocKeys;
    }
    LPWCH raw = GetEnvironmentStringsW();
    if (raw) {
        for (const wchar_t* p = raw; *p; p += wcslen(p) + 1) {
            std::wstring e(p);
            if (e.rfind(L"LASECSIMUL_SESSION_EXECUTION_ID=", 0) == 0 ||
                e.rfind(L"LASECSIMUL_RUNTIME_INSTANCE_ID=", 0) == 0 ||
                e.rfind(L"LASECSIMUL_LAUNCH_GENERATION=", 0) == 0) continue;
            if (std::any_of(skipped.begin(), skipped.end(), [&](const std::wstring& key) { return e.rfind(key + L"=", 0) == 0; }))
                continue;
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

#if defined(_WIN32)
/*
 * LQEMU P5 (docs/85, etapa 4): o QEMU como biblioteca deste processo. O laço principal dele roda numa thread; a vCPU é uma fibra
 * da worker do Scheduler, que a executa onde antes esperaria o QEMU (Scheduler::artifactAnsweredSoon). Trocar de fibra é uma
 * chamada, não o despertar de uma thread: ~0,1 us contra ~8 us por troca (engine/integration/bench/sync_bench.c).
 *
 * Um QEMU dentro do processo por vez (o resto, processo separado como sempre). Cada partida carrega um módulo novo da biblioteca
 * (o estado global do QEMU é do módulo): a primeira, o arquivo; as seguintes, uma cópia dele com outro nome. Só a biblioteca
 * autocontida (lqemu_abi() & 1: a glib dentro dela) pode ser carregada de novo; a outra dividiria a glib do processo com o módulo
 * anterior, e fica numa partida por processo. O módulo de uma partida que terminou fica carregado (o QEMU deixa a thread do RCU).
 */
class QemuProcessManager::Inproc {
public:
    // LASECSIMUL_LQEMU_TRACE=1: cada passo da vida do QEMU de dentro no stderr do Core
    static void trace(const char* what, const void* self = nullptr) {
        static const bool on = [] { const char* v = std::getenv("LASECSIMUL_LQEMU_TRACE"); return v && *v && *v != '0'; }();
        if (on) std::fprintf(stderr, "[LQEMU_HOST] %s %p thread=%lu\n", what, self, GetCurrentThreadId());
    }

    static bool wanted() {
        const char* mode = std::getenv("LASECSIMUL_QEMU_INPROC");
        return mode && std::string_view(mode) == "fiber";
    }

    // qemu-system-arm.exe -> lqemu-arm.dll, na mesma pasta
    static std::string libraryFor(const std::string& binary) {
        std::string dir = binary, base = binary;
        const size_t slash = dir.find_last_of("\\/");
        dir = slash == std::string::npos ? std::string(".") : dir.substr(0, slash);
        base = slash == std::string::npos ? base : base.substr(slash + 1);
        std::string arch = base.rfind("qemu-system-", 0) == 0 ? base.substr(12) : base;
        if (arch.size() > 4 && arch.compare(arch.size() - 4, 4, ".exe") == 0) arch.resize(arch.size() - 4);
        return dir + "\\lqemu-" + arch + ".dll";
    }

    static bool claim(const QemuLaunchSpec& spec) {
        if (!wanted() || GetFileAttributesA(libraryFor(spec.binary).c_str()) == INVALID_FILE_ATTRIBUTES) return false;
        std::lock_guard<std::mutex> guard(s_mutex);
        if (s_active || (s_loads > 0 && !s_selfContained)) return false;
        s_active = true;
        return true;
    }

    ~Inproc() {
        trace("destrutor", this);
        if (m_shared->running.load(std::memory_order_acquire) || m_mainThread.joinable())
            stop(std::chrono::milliseconds(3000));
        const bool ended = !m_shared->running.load(std::memory_order_acquire) && !m_mainThread.joinable();
        // A timed-out DLL remains loaded and claimed. Its thread retains Shared.
        if (m_mainThread.joinable()) m_mainThread.detach();
        if (m_reader.joinable()) {
            if (ended) m_reader.join(); else m_reader.detach();
        }
        if (ended) release(std::chrono::steady_clock::now());
        m_wake->closeUntil(std::chrono::steady_clock::now());
    }

    void start(const QemuLaunchSpec& spec) {
        trace("start", this);
        const std::string original = libraryFor(spec.binary);
        if (!spec.diagnostics.empty()) appendLog(spec.diagnostics.data(), spec.diagnostics.size());
        // _putenv_s, não SetEnvironmentVariable: o getenv() do QEMU lê a cópia do runtime C (o mesmo ucrtbase.dll deste processo)
        const char* transportTrace = std::getenv("LASECSIMUL_LQEMU_TRANSPORT_TRACE");
        if (transportTrace && std::strcmp(transportTrace, "1") == 0 && !spec.args.empty() &&
            spec.args.front().starts_with("LasecSimul-vnextb-")) {
            std::string coreEvent, artifactEvent;
            for (const auto& [key, value] : spec.environment) {
                if (key == "LASECSIMUL_VNEXT_B_CORE_EVENT") coreEvent = value;
                if (key == "LASECSIMUL_VNEXT_B_ARTIFACT_EVENT") artifactEvent = value;
            }
            const std::string line = "[LQEMU_HOST_OBJECTS] mapping=" + spec.args.front() +
                " core=" + coreEvent + " artifact=" + artifactEvent + "\n";
            appendLog(line.data(), line.size());
        }
        const auto put = [](const std::string& key, const std::string& value) {
            _putenv_s(key.c_str(), value.c_str());
            std::lock_guard<std::mutex> guard(g_inprocKeysMutex);
            const std::wstring wide(key.begin(), key.end());
            if (std::find(g_inprocKeys.begin(), g_inprocKeys.end(), wide) == g_inprocKeys.end()) g_inprocKeys.push_back(wide);
        };
        for (const auto& [key, value] : spec.environment) put(key, value);
        if (spec.runtimeIdentity.sessionExecutionId != 0 || spec.runtimeIdentity.runtimeInstanceId != 0 ||
            spec.runtimeIdentity.launchGeneration != 0) {
            put("LASECSIMUL_SESSION_EXECUTION_ID", std::to_string(spec.runtimeIdentity.sessionExecutionId));
            put("LASECSIMUL_RUNTIME_INSTANCE_ID", std::to_string(spec.runtimeIdentity.runtimeInstanceId));
            put("LASECSIMUL_LAUNCH_GENERATION", std::to_string(spec.runtimeIdentity.launchGeneration));
        }
        for (const auto& [key, value] : spec.environment)
            if (key == "LASECSIMUL_VNEXT_B_ARTIFACT_EVENT") m_wake->setEvent(OpenEventA(EVENT_MODIFY_STATE, FALSE, value.c_str()));
        m_dll = load(original);
        trace(m_dll ? "carregou" : "NAO carregou", m_dll);
        if (!m_dll) {
            release(std::chrono::steady_clock::now());
            throw std::runtime_error("LQEMU: não carregou " + original + " (erro " + std::to_string(GetLastError()) + ")");
        }
        m_main = reinterpret_cast<int (*)(int, char**)>(GetProcAddress(m_dll, "lqemu_main"));
        m_setHost = reinterpret_cast<void (*)(void*, void (*)(void*), void*)>(GetProcAddress(m_dll, "lqemu_set_host"));
        m_vcpuArg = reinterpret_cast<void* (*)()>(GetProcAddress(m_dll, "lqemu_vcpu_arg"));
        m_vcpuMain = reinterpret_cast<void (*)(void*)>(GetProcAddress(m_dll, "lqemu_vcpu_main"));
        m_shutdown = reinterpret_cast<void (*)()>(GetProcAddress(m_dll, "lqemu_shutdown"));
        m_prepareVcpuStop = reinterpret_cast<void (*)()>(GetProcAddress(m_dll, "lqemu_vcpu_prepare_stop"));
        const auto quiescent = reinterpret_cast<unsigned (*)()>(GetProcAddress(m_dll, "lqemu_vcpu_quiescent"));
        const auto logPipe = reinterpret_cast<void* (*)()>(GetProcAddress(m_dll, "lqemu_log_pipe"));
        const auto abi = reinterpret_cast<unsigned (*)()>(GetProcAddress(m_dll, "lqemu_abi"));
        const auto setFiber = reinterpret_cast<void (*)(int)>(GetProcAddress(m_dll, "lqemu_set_fiber"));
        const auto stopProtocol = reinterpret_cast<unsigned (*)()>(GetProcAddress(m_dll, "lqemu_stop_protocol"));
        const auto stopProtocolEx = reinterpret_cast<unsigned (*)(unsigned)>(GetProcAddress(m_dll, "lqemu_stop_protocol_ex"));
        if (!m_main || !m_setHost || !m_vcpuArg || !m_vcpuMain || !setFiber) {
            release(std::chrono::steady_clock::now());
            throw std::runtime_error("LQEMU: " + original + " sem as funções esperadas");
        }
        {
            std::lock_guard<std::mutex> guard(s_mutex);
            ++s_loads;
            s_selfContained = abi && (abi() & 1u) != 0;
        }
        setFiber(1);
        if (m_prepareVcpuStop && m_shutdown) {
            if (stopProtocolEx) {
                m_twoPhaseStop = quiescent && stopProtocolEx(3) == 3;
                if (m_twoPhaseStop) m_vcpuQuiescent = quiescent;
            } else {
                m_twoPhaseStop = stopProtocol && stopProtocol() == 2;
            }
        }
        if (logPipe) {
            if (HANDLE pipe = static_cast<HANDLE>(logPipe())) {
                m_reader = std::thread([shared = m_shared, pipe] {
                    char buffer[4096];
                    DWORD read = 0;
                    while (ReadFile(pipe, buffer, sizeof(buffer), &read, nullptr) && read > 0) shared->append(buffer, read);
                    CloseHandle(pipe);
                });
            }
        }
        m_shared->args.push_back("qemu");
        m_shared->args.insert(m_shared->args.end(), spec.args.begin(), spec.args.end());
        for (std::string& a : m_shared->args) m_shared->argv.push_back(a.data());
        m_shared->argv.push_back(nullptr);
        m_shared->running.store(true, std::memory_order_release);
        // A thread e o QEMU guardam o estado compartilhado: se o QEMU não terminar, ele fica vivo com eles
        m_mainThread = std::thread([shared = m_shared, main = m_main] {
            trace("lqemu_main entra", shared.get());
            const int status = main(static_cast<int>(shared->argv.size() - 1), shared->argv.data());
            trace("lqemu_main voltou", shared.get());
            const std::string line = "[LQEMU] o laço principal terminou (" + std::to_string(status) + ")\n";
            // The pipe reader can still hold the final bytes of a DLL log
            // line. Keep this host-generated status separate so it cannot
            // split that line between two ReadFile chunks.
            shared->setExitLine(line);
            shared->running.store(false, std::memory_order_release);
        });
    }

    bool drive() {
        std::lock_guard<std::mutex> guard(m_driveMutex); // stop() espera a fibra devolver a vez
        if (m_stopping || !m_shared->running.load(std::memory_order_acquire)) return false;
        if (!ensureFiber()) return false;
        SwitchToFiber(m_vcpuFiber);
        return true;
    }

    // A current DLL can unwind on its owner thread before the I/O loop exits.
    // Older DLLs keep the suspended-fiber behavior and the module stays loaded.
    bool stop(std::chrono::milliseconds timeout) {
        trace("stop", this);
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        {
            std::lock_guard<std::mutex> guard(m_driveMutex);
            m_stopping = true;
            if (m_twoPhaseStop && !m_vcpuExited && m_shared->running.load(std::memory_order_acquire)) {
                // I/O cleanup can itself call run_on_cpu(). Keep servicing the
                // owner fiber until cleanup releases it; never run guest code.
                while (!ensureFiber()) {
                    if ((m_vcpuFiber && GetCurrentThreadId() != m_owner) ||
                        std::chrono::steady_clock::now() >= deadline) return false;
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
                if (!m_vcpuExited) {
                    trace("fibra encerrando", this);
                    m_prepareVcpuStop();
                    SwitchToFiber(m_vcpuFiber);
                    // Protocol 3 can yield while admitted producers drain.
                    // I/O cleanup may start only after the owner explicitly
                    // publishes quiescence, within the same stop deadline.
                    while (m_vcpuQuiescent && !m_vcpuExited && !m_vcpuQuiescent()) {
                        if (std::chrono::steady_clock::now() >= deadline) return false;
                        SwitchToFiber(m_vcpuFiber);
                        if (!m_vcpuExited && !m_vcpuQuiescent())
                            std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    }
                    if (m_vcpuQuiescent) trace("owner quiescent", this);
                    if (!m_shutdownRequested) {
                        m_shutdown();
                        m_shutdownRequested = true;
                    }
                    while (!m_vcpuExited) {
                        if (std::chrono::steady_clock::now() >= deadline) return false;
                        SwitchToFiber(m_vcpuFiber);
                        if (!m_vcpuExited) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    }
                    trace("fibra finalizada", this);
                }
            } else if (m_shared->running.load(std::memory_order_acquire) && m_vcpuFiber && !m_vcpuExited &&
                m_prepareVcpuStop && GetCurrentThreadId() == m_owner) {
                // Only the owning worker may resume this fiber: QEMU's TLS and
                // RCU registration belong to that native thread. Stop before
                // asking the I/O loop to destroy any CPU/device state.
                trace("fibra encerrando", this);
                m_prepareVcpuStop();
                SwitchToFiber(m_vcpuFiber);
                if (!m_vcpuExited) return false;
                trace("fibra finalizada", this);
            }
        }
        if (m_shared->running.load(std::memory_order_acquire)) {
            if (!m_shutdown) return false; // biblioteca antiga: fica até o processo terminar
            trace("shutdown", this);
            if (!m_shutdownRequested) {
                m_shutdown();
                m_shutdownRequested = true;
            }
            trace("shutdown pedido", this);
            while (m_shared->running.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            if (m_shared->running.load(std::memory_order_acquire)) return false;
        }
        if (m_mainThread.joinable()) {
            // running=false means the entry point returned, not that native
            // thread cleanup (including DLL TLS destructors) has completed.
            const auto remaining = (std::max)(std::chrono::milliseconds::zero(),
                std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()));
            const DWORD waitMs = static_cast<DWORD>(std::min<int64_t>(remaining.count(), INFINITE - 1u));
            if (WaitForSingleObject(platform::windowsThreadHandle(m_mainThread), waitMs) != WAIT_OBJECT_0) return false;
            m_mainThread.join();
            trace("main thread joined", this);
        }
        return release(deadline);
    }

    bool running() const { return m_shared->running.load(std::memory_order_acquire); }

    std::string logs() const {
        std::lock_guard<std::mutex> lock(m_shared->logMutex);
        std::string result = m_shared->logs;
        if (!m_shared->exitLine.empty()) {
            if (!result.empty() && result.back() != '\n') result += '\n';
            result += m_shared->exitLine;
        }
        return result;
    }

private:
    bool ensureFiber() {
        if (m_vcpuFiber) return GetCurrentThreadId() == m_owner;
        void* cpu = m_vcpuArg();
        if (!cpu) return false;
        void* host = IsThreadAFiber() ? GetCurrentFiber() : ConvertThreadToFiber(nullptr);
        if (!host) return false;
        m_owner = GetCurrentThreadId();
        m_hostFiber = host;
        m_cpu = cpu;
        if (!m_wakePublished) {
            InprocWakeTarget::retainForLoadedModule(m_wake);
            m_wakePublished = true;
        }
        m_setHost(host, &Inproc::wake, m_wake.get());
        m_vcpuFiber = CreateFiberEx(64 * 1024, 16 * 1024 * 1024, 0, &Inproc::vcpu, this);
        if (m_vcpuFiber) trace("fibra criada", m_vcpuFiber);
        return m_vcpuFiber != nullptr;
    }

    // Um módulo novo por partida: a primeira carrega o arquivo; as seguintes, uma cópia dele com outro nome, numa pasta temporária.
    // As DLLs de que ele depende continuam vindo da pasta original.
    static HMODULE load(const std::string& original) {
        const size_t slash = original.find_last_of("\\/");
        const std::string dir = slash == std::string::npos ? std::string(".") : original.substr(0, slash);
        std::string path = original;
        unsigned loads = 0;
        {
            std::lock_guard<std::mutex> guard(s_mutex);
            loads = s_loads;
        }
        if (loads > 0) {
            char temp[MAX_PATH];
            const DWORD length = GetTempPathA(MAX_PATH, temp);
            const std::string folder = std::string(temp, length) + "lasecsimul-lqemu";
            CreateDirectoryA(folder.c_str(), nullptr);
            // As cópias de processos que já terminaram (as carregadas não se deixam apagar)
            WIN32_FIND_DATAA found;
            HANDLE search = FindFirstFileA((folder + "\\*-lqemu-*.dll").c_str(), &found);
            if (search != INVALID_HANDLE_VALUE) {
                do DeleteFileA((folder + "\\" + found.cFileName).c_str());
                while (FindNextFileA(search, &found));
                FindClose(search);
            }
            path = folder + "\\" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(loads) + "-" +
                   (slash == std::string::npos ? original : original.substr(slash + 1));
            // Uma cópia, não um vínculo: o carregador reconhece o vínculo como o mesmo arquivo e devolve o módulo já carregado
            DeleteFileA(path.c_str());
            if (!CopyFileA(original.c_str(), path.c_str(), FALSE)) return nullptr;
        }
        std::wstring wide(dir.begin(), dir.end());
        DLL_DIRECTORY_COOKIE cookie = AddDllDirectory(wide.c_str());
        HMODULE module = LoadLibraryExA(path.c_str(), nullptr,
                                        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_USER_DIRS |
                                            LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (cookie) RemoveDllDirectory(cookie);
        return module;
    }

    // Deixa a vez a uma próxima partida dentro do processo (o módulo fica carregado; ver o comentário da classe). Só com o QEMU
    // terminado: até lá ele pode chamar wake().
    bool release(std::chrono::steady_clock::time_point deadline) {
        trace("release", this);
        if (!m_wake->closeUntil(deadline)) return false;
        if (m_vcpuFiber) {
            DeleteFiber(m_vcpuFiber);
            m_vcpuFiber = nullptr;
        }
        if (m_claimed) {
            m_claimed = false;
            std::lock_guard<std::mutex> guard(s_mutex);
            s_active = false;
        }
        return true;
    }

    void appendLog(const char* data, size_t len) { m_shared->append(data, len); }

    static void CALLBACK vcpu(void* self) {
        auto* p = static_cast<Inproc*>(self);
        p->m_vcpuMain(p->m_cpu);
        // Returning from a Windows fiber entry exits the entire owner thread.
        // A cooperative DLL instead returns here after unwinding its loop.
        p->m_vcpuExited = true;
        SwitchToFiber(p->m_hostFiber);
        std::terminate(); // a finished fiber is deleted, never resumed
    }
    // Outra thread do QEMU chutou a vCPU: a campainha de sempre acorda a worker, que a executa
    static void wake(void* opaque) {
        static_cast<InprocWakeTarget*>(opaque)->signal();
    }

    // O que as threads do QEMU (o laço principal, o leitor do log, os chutes) usam: vive enquanto alguma delas viver
    struct Shared {
        std::atomic<bool> running{false};
        std::vector<std::string> args;
        std::vector<char*> argv;
        std::mutex logMutex;
        std::string logs;
        std::string exitLine;
        void setExitLine(std::string line) {
            std::lock_guard<std::mutex> lock(logMutex);
            exitLine = std::move(line);
        }
        void append(const char* data, size_t len) {
            std::lock_guard<std::mutex> lock(logMutex);
            logs.append(data, len);
            if (logs.size() > (1u << 20)) logs.erase(0, logs.size() - (1u << 19));
        }
    };

    static inline std::mutex s_mutex;
    static inline bool s_active = false;
    static inline unsigned s_loads = 0;
    static inline bool s_selfContained = false;

    std::shared_ptr<Shared> m_shared = std::make_shared<Shared>();
    std::shared_ptr<InprocWakeTarget> m_wake = std::make_shared<InprocWakeTarget>();
    bool m_wakePublished = false;
    bool m_claimed = true; // claim() já marcou s_active
    HMODULE m_dll = nullptr;
    int (*m_main)(int, char**) = nullptr;
    void (*m_setHost)(void*, void (*)(void*), void*) = nullptr;
    void* (*m_vcpuArg)() = nullptr;
    void (*m_vcpuMain)(void*) = nullptr;
    void (*m_shutdown)() = nullptr;
    void (*m_prepareVcpuStop)() = nullptr;
    unsigned (*m_vcpuQuiescent)() = nullptr;
    bool m_twoPhaseStop = false;
    bool m_shutdownRequested = false;
    std::thread m_reader;
    std::thread m_mainThread;
    std::mutex m_driveMutex;
    bool m_stopping = false;
    void* m_vcpuFiber = nullptr;
    void* m_hostFiber = nullptr;
    bool m_vcpuExited = false;
    void* m_cpu = nullptr;
    DWORD m_owner = 0;
};
#else
class QemuProcessManager::Inproc {
public:
    static bool claim(const QemuLaunchSpec&) { return false; }
    void start(const QemuLaunchSpec&) {}
    bool drive() { return false; }
    bool stop(std::chrono::milliseconds) { return true; }
    bool running() const { return false; }
    std::string logs() const { return {}; }
};
#endif

QemuProcessManager::QemuProcessManager() : m_impl(std::make_unique<Impl>()) {}
QemuProcessManager::~QemuProcessManager() = default;

void QemuProcessManager::start(const QemuLaunchSpec& spec) {
    if (Inproc::claim(spec)) {
        m_inproc = std::make_unique<Inproc>();
        m_inproc->start(spec);
        return;
    }
    m_impl->start(spec);
}
bool QemuProcessManager::stop(std::chrono::milliseconds timeout) { return m_inproc ? m_inproc->stop(timeout) : m_impl->stop(timeout); }
void QemuProcessManager::kill() {
    if (m_inproc) m_inproc->stop(std::chrono::milliseconds(500));
    else m_impl->kill();
}
bool QemuProcessManager::isRunning() const { return m_inproc ? m_inproc->running() : m_impl->isRunning(); }
uint64_t QemuProcessManager::processId() const {
#if defined(_WIN32)
    if (m_inproc) return 0; // não há processo do QEMU: um teste que o matasse mataria o Core
#endif
    return m_impl->processId();
}
std::string QemuProcessManager::logs() const { return m_inproc ? m_inproc->logs() : m_impl->logs(); }
bool QemuProcessManager::drive() { return m_inproc && m_inproc->drive(); }

} // namespace lasecsimul::mcu::qemu
