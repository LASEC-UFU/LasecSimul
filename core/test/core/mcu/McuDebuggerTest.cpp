// "Debug MCU": o QEMU nasce parado (-S) e quem manda o chip andar e' o GDB. O tempo simulado tem de
// andar depois do primeiro "continuar" e ficar congelado, exatamente, enquanto o depurador segura o chip.
// Antes o QEMU parado para o depurador nao entrava no lockstep, o Core esperava por ele e a simulacao
// ficava em zero para sempre.
//
// Firmware: qualquer um serve (LASECSIMUL_TEST_UART_ECHO_FIRMWARE, o mesmo de mcu_uart_rx_vnext_b). O
// teste fala o protocolo remoto do GDB direto na porta, entao nao precisa do GDB instalado.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif
#include "mcu/McuComponent.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "session/SimulationSession.hpp"

using namespace lasecsimul;
using namespace lasecsimul::session;

namespace {

void setEnv(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value);
#else
    setenv(name, value, 1);
#endif
}

#ifdef _WIN32
using Socket = SOCKET;
constexpr Socket kNoSocket = INVALID_SOCKET;
void closeSocket(Socket s) { closesocket(s); }
#else
using Socket = int;
constexpr Socket kNoSocket = -1;
void closeSocket(Socket s) { close(s); }
#endif

sockaddr_in loopback(uint16_t port) {
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(port);
    return address;
}

uint16_t freePort() {
    const Socket s = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address = loopback(0);
    socklen_t length = sizeof(address);
    const bool ok = s != kNoSocket && bind(s, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0 &&
                    getsockname(s, reinterpret_cast<sockaddr*>(&address), &length) == 0;
    if (s != kNoSocket) closeSocket(s);
    return ok ? ntohs(address.sin_port) : 0;
}

/** Cliente minimo do protocolo remoto do GDB. */
class GdbRemote {
public:
    ~GdbRemote() { if (m_socket != kNoSocket) closeSocket(m_socket); }
    bool connectTo(uint16_t port) {
        m_socket = socket(AF_INET, SOCK_STREAM, 0);
        const sockaddr_in address = loopback(port);
        if (connect(m_socket, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) return false;
#ifdef _WIN32
        const DWORD timeout = 10000;
#else
        const timeval timeout{10, 0};
#endif
        setsockopt(m_socket, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
        return true;
    }
    void sendRaw(const std::string& bytes) { send(m_socket, bytes.data(), static_cast<int>(bytes.size()), 0); }
    void command(const std::string& text) {
        unsigned sum = 0;
        for (const unsigned char c : text) sum += c;
        char tail[4];
        std::snprintf(tail, sizeof(tail), "#%02x", sum & 0xFFu);
        sendRaw("$" + text + tail);
    }
    /** Proximo pacote, ja' confirmado; vazio se o QEMU nao respondeu em 10 s. */
    std::string reply() {
        for (;;) {
            const size_t start = m_received.find('$');
            const size_t end = start == std::string::npos ? std::string::npos : m_received.find('#', start);
            if (end != std::string::npos && m_received.size() >= end + 3) {
                const std::string packet = m_received.substr(start + 1, end - start - 1);
                m_received.erase(0, end + 3);
                sendRaw("+");
                return packet;
            }
            char buffer[1024];
            const auto count = recv(m_socket, buffer, sizeof(buffer), 0);
            if (count <= 0) return {};
            m_received.append(buffer, static_cast<size_t>(count));
        }
    }

private:
    Socket m_socket = kNoSocket;
    std::string m_received;
};

} // namespace

int main() {
    const char* firmwareEnv = std::getenv("LASECSIMUL_TEST_UART_ECHO_FIRMWARE");
    if (!firmwareEnv || !*firmwareEnv) {
        std::fprintf(stderr, "PULADO: defina LASECSIMUL_TEST_UART_ECHO_FIRMWARE.\n");
        return 0;
    }
    const std::filesystem::path firmware = std::filesystem::u8path(firmwareEnv);
    const char* qemuOverride = std::getenv("LASECSIMUL_TEST_QEMU_BINARY");
    const std::filesystem::path adapterPath = ESP32_ADAPTER_DLL_PATH;
    const std::filesystem::path qemuPath =
        (qemuOverride && *qemuOverride) ? std::filesystem::u8path(qemuOverride) : std::filesystem::path(QEMU_REAL_BINARY_PATH);
    if (!std::filesystem::exists(firmware) || !std::filesystem::exists(adapterPath) || !std::filesystem::exists(qemuPath)) {
        std::fprintf(stderr, "PULADO: firmware, adapter ou QEMU ausente.\n");
        return 0;
    }
    setEnv("LASECSIMUL_NETWORK_MODE", "disabled");
    setEnv("LASECSIMUL_MCU_TRANSPORT", "VNEXT_B");
#ifdef _WIN32
    WSADATA sockets{};
    WSAStartup(MAKEWORD(2, 2), &sockets);
#endif

    plugins::GlobalPluginCache cache;
    cache.setActiveMcuModule("espressif.esp32", cache.loader().loadMcuPlugin(adapterPath));
    SimulationSession session(cache);
    session.registerKnownMcuTypes();
    session.components().registerFactory("test.esp32", [&session](const registry::ComponentParams&) {
        return std::make_unique<mcu::McuComponent>(session.mcus().create("espressif.esp32"), session.scheduler());
    });
    const uint32_t esp32 = session.addComponent("test.esp32", {});
    session.scheduler().setRealTimeRate(1.0);
    const std::string arena = "lasecsimul-debugger-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    McuDebugOptions debug;
    debug.gdbPort = freePort();
    debug.startPaused = true;
    session.beginExecutionIfNeeded();
    session.scheduler().start();
    try {
        session.loadMcuFirmware(esp32, firmware, arena, qemuPath.string(), debug);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "FALHOU: firmware nao subiu: %s\n", error.what());
        session.stopSimulation();
        return 1;
    }

    int failures = 0;
    const auto expect = [&](bool ok, const char* what) {
        std::fprintf(stderr, "%s: %s\n", ok ? "OK" : "FALHOU", what);
        if (!ok) ++failures;
    };
    const auto advancedMsIn = [&](int hostMs) {
        const uint64_t start = session.scheduler().nowNs();
        std::this_thread::sleep_for(std::chrono::milliseconds(hostMs));
        const double ms = static_cast<double>(session.scheduler().nowNs() - start) / 1e6;
        std::fprintf(stderr, "  em %d ms reais a simulacao andou %.3f ms\n", hostMs, ms);
        return ms;
    };
    {
        GdbRemote gdb;
        expect(gdb.connectTo(debug.gdbPort), "GDB conecta");
        gdb.command("?");
        expect(gdb.reply().rfind("T", 0) == 0, "chip parado para o depurador");
        expect(advancedMsIn(300) == 0.0, "tempo simulado congelado antes do primeiro continuar");
        for (int round = 1; round <= 3; ++round) {
            gdb.command("c");
            // A primeira volta inclui a traducao do boot: basta andar; as seguintes seguem o tempo real.
            expect(advancedMsIn(1000) > (round == 1 ? 100.0 : 700.0), "a simulacao anda depois de continuar");
            gdb.sendRaw("\x03");
            expect(gdb.reply().rfind("T", 0) == 0, "o chip para quando o depurador pede");
            // Como a extensao: espera o circuito mostrar tudo o que o chip fez, e so' entao pausa a simulacao.
            const auto asked = std::chrono::steady_clock::now();
            session.settleMcuDebug(esp32);
            expect(std::chrono::steady_clock::now() - asked < std::chrono::milliseconds(500), "o circuito alcanca o chip parado");
            expect(advancedMsIn(300) == 0.0, "tempo simulado congelado com o chip parado");
            if (round == 2) continue; // uma volta sem a pausa do Core: so' o chip segura o tempo
            session.scheduler().pause();
            gdb.command("c");
            expect(advancedMsIn(200) == 0.0, "pausada, a simulacao espera mesmo com o chip solto");
            session.scheduler().resume();
            expect(advancedMsIn(500) > 350.0, "retomada, chip e circuito andam juntos");
            gdb.sendRaw("\x03");
            expect(gdb.reply().rfind("T", 0) == 0, "o chip para de novo");
            session.settleMcuDebug(esp32);
        }
    }
    session.stopSimulation();
    if (failures) return 1;
    std::printf("Debug MCU: continuar, parar e tempo congelado OK\n");
    return 0;
}
