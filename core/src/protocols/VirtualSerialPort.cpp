#include "VirtualSerialPort.hpp"

#if !defined(_WIN32)

#include "HostSerialPort.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <stdexcept>
#include <sys/file.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

namespace lasecsimul::protocols {

namespace {

using Clock = std::chrono::steady_clock;

volatile std::sig_atomic_t g_stop = 0;
void requestStop(int) { g_stop = 1; }

[[noreturn]] void failWithErrno(const std::string& what) {
    throw std::runtime_error(what + ": " + std::strerror(errno));
}

bool validPortName(const std::string& name) {
    return !name.empty() && name.size() <= 24 && std::isalpha(static_cast<unsigned char>(name[0])) &&
           std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isalnum(c) || c == '_'; }) &&
           name.rfind(kVirtualPortPrivatePrefix, 0) != 0;
}

/** A pasta precisa ser nossa: em /tmp, outro usuario poderia te-la criado antes com os links dele. */
void prepareDirectory(const std::string& directory) {
    if (mkdir(directory.c_str(), 0700) != 0 && errno != EEXIST) failWithErrno("Nao foi possivel criar " + directory);
    struct stat info {};
    if (lstat(directory.c_str(), &info) != 0) failWithErrno("Nao foi possivel consultar " + directory);
    if (!S_ISDIR(info.st_mode) || info.st_uid != getuid()) throw std::runtime_error(directory + " nao pertence a este usuario");
}

/** Uma ponta do par. `slave` fica aberto aqui para a ponta nao "desligar" quando nenhum programa a usa. */
struct PortEnd {
    int master = -1;
    int slave = -1;
    std::string link;

    void create(const std::string& linkPath) {
        master = posix_openpt(O_RDWR | O_NOCTTY);
        if (master < 0 || grantpt(master) != 0 || unlockpt(master) != 0) failWithErrno("Nao foi possivel criar o pseudoterminal");
        fcntl(master, F_SETFD, FD_CLOEXEC);
        fcntl(master, F_SETFL, O_NONBLOCK);
        const char* device = ptsname(master);
        if (!device) failWithErrno("Pseudoterminal sem nome");
        slave = open(device, O_RDWR | O_NOCTTY | O_CLOEXEC);
        if (slave < 0) failWithErrno(std::string("Nao foi possivel abrir ") + device);
        termios tty{};
        if (tcgetattr(slave, &tty) != 0) failWithErrno("Falha ao consultar o pseudoterminal");
        cfmakeraw(&tty);  // sem eco nem traducao de fim de linha: so' bytes, como um cabo
        if (tcsetattr(slave, TCSANOW, &tty) != 0) failWithErrno("Falha ao configurar o pseudoterminal");
        // Um link que sobrou de um processo morto e' trocado de uma vez, sem instante sem link.
        const std::string temporary = linkPath + "." + std::to_string(getpid());
        unlink(temporary.c_str());
        if (symlink(device, temporary.c_str()) != 0) failWithErrno("Nao foi possivel criar " + linkPath);
        if (rename(temporary.c_str(), linkPath.c_str()) != 0) failWithErrno("Nao foi possivel criar " + linkPath);
        link = linkPath;
    }

    ~PortEnd() {
        if (!link.empty()) unlink(link.c_str());
        if (slave >= 0) close(slave);
        if (master >= 0) close(master);
    }
};

/** Um sentido do cabo. Enquanto o leitor nao abre espaco, a origem tambem espera (nada se perde numa
 * rajada); se ninguem le' por `kUnreadLimit`, os bytes sao descartados, como num cabo solto. */
class Wire {
public:
    Wire(int from, int to) : m_from(from), m_to(to) {}

    short wantedFromSource() const { return m_size == 0 ? POLLIN : 0; }
    short wantedFromTarget() const { return m_size != 0 ? POLLOUT : 0; }

    void transfer(short sourceEvents, short targetEvents) {
        if (m_size == 0 && (sourceEvents & POLLIN)) {
            const ssize_t got = read(m_from, m_buffer.data(), m_buffer.size());
            if (got > 0) {
                m_start = 0;
                m_size = static_cast<size_t>(got);
                m_lastProgress = Clock::now();
                targetEvents |= POLLOUT;
            }
        }
        if (m_size != 0 && (targetEvents & POLLOUT)) {
            const ssize_t sent = write(m_to, m_buffer.data() + m_start, m_size);
            if (sent > 0) {
                m_start += static_cast<size_t>(sent);
                m_size -= static_cast<size_t>(sent);
                m_lastProgress = Clock::now();
            }
        }
        if (m_size != 0 && Clock::now() - m_lastProgress > kUnreadLimit) m_size = 0;
    }

private:
    static constexpr std::chrono::milliseconds kUnreadLimit{500};
    int m_from;
    int m_to;
    std::array<uint8_t, 4096> m_buffer{};
    size_t m_start = 0;
    size_t m_size = 0;
    Clock::time_point m_lastProgress{};
};

/** O link publico ainda aponta para o nosso pseudoterminal? */
bool linkStillOurs(const PortEnd& end) {
    struct stat link {}, device {};
    return stat(end.link.c_str(), &link) == 0 && fstat(end.slave, &device) == 0 && link.st_rdev == device.st_rdev;
}

} // namespace

std::string virtualSerialPortDirectory() {
    if (const char* configured = std::getenv("LASECSIMUL_VIRTUAL_PORT_DIR"); configured && *configured) return configured;
    if (const char* runtime = std::getenv("XDG_RUNTIME_DIR"); runtime && *runtime) return std::string(runtime) + "/lasecsimul";
    return "/tmp/lasecsimul-" + std::to_string(getuid());
}

int runVirtualSerialPort(const std::string& name) {
    int lock = -1;
    try {
        if (!validPortName(name)) throw std::runtime_error("Nome de porta invalido: " + name);
        const std::string directory = virtualSerialPortDirectory();
        prepareDirectory(directory);

        // A trava diz que a porta esta' viva: some com o processo, mesmo se ele for morto.
        const std::string lockPath = directory + "/." + name + ".lock";
        lock = open(lockPath.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (lock < 0) failWithErrno("Nao foi possivel criar " + lockPath);
        if (flock(lock, LOCK_EX | LOCK_NB) != 0) throw std::runtime_error("A porta virtual " + name + " ja existe");
        const std::string pid = std::to_string(getpid()) + "\n";
        if (ftruncate(lock, 0) != 0 || write(lock, pid.data(), pid.size()) != static_cast<ssize_t>(pid.size())) {
            failWithErrno("Nao foi possivel escrever " + lockPath);
        }

        struct sigaction action {};
        action.sa_handler = requestStop;
        sigaction(SIGTERM, &action, nullptr);
        sigaction(SIGINT, &action, nullptr);
        sigaction(SIGHUP, &action, nullptr);

        PortEnd simulation, program;
        simulation.create(directory + "/" + virtualPortPrivateName(name));
        program.create(directory + "/" + name);  // por ultimo: quando COM3 aparece, o par esta' pronto
        Wire toProgram(simulation.master, program.master);
        Wire toSimulation(program.master, simulation.master);

        auto lastLinkCheck = Clock::now();
        while (!g_stop) {
            pollfd ends[2] = {
                {simulation.master, static_cast<short>(toProgram.wantedFromSource() | toSimulation.wantedFromTarget()), 0},
                {program.master, static_cast<short>(toSimulation.wantedFromSource() | toProgram.wantedFromTarget()), 0},
            };
            if (poll(ends, 2, 500) < 0 && errno != EINTR) failWithErrno("Falha esperando dados");
            toProgram.transfer(ends[0].revents, ends[1].revents);
            toSimulation.transfer(ends[1].revents, ends[0].revents);
            if (const auto now = Clock::now(); now - lastLinkCheck >= std::chrono::milliseconds(500)) {
                if (!linkStillOurs(program)) {
                    program.link.clear();  // outro o apagou (ou trocou): nao e' mais nosso para apagar
                    break;
                }
                lastLinkCheck = now;
            }
        }
        unlink(lockPath.c_str());
        close(lock);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        if (lock >= 0) close(lock);
        return 1;
    }
}

} // namespace lasecsimul::protocols

#endif
