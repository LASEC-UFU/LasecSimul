// Porta serial virtual do Linux/macOS: o par de pseudoterminais que faz o papel do com0com. O teste faz
// os dois papeis -- a simulacao (HostSerialPort abrindo "COM3") e o outro programa (abrindo o link COM3
// como um terminal serial qualquer) -- com o par vivo em outro processo, como no produto.
#include "protocols/HostSerialPort.hpp"
#include "protocols/VirtualSerialPort.hpp"

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <numeric>
#include <string>
#include <sys/wait.h>
#include <termios.h>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace lasecsimul::protocols;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

static int failures = 0;

static void check(bool ok, const std::string& what) {
    std::printf("  %s: %s\n", ok ? "OK" : "FALHOU", what.c_str());
    if (!ok) ++failures;
}

template <typename Condition>
static bool waitUntil(Condition condition, std::chrono::milliseconds limit) {
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (!condition()) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(5ms);
    }
    return true;
}

static pid_t startPort(const std::string& name) {
    const pid_t child = fork();
    if (child == 0) _exit(runVirtualSerialPort(name));
    return child;
}

static bool exited(pid_t child, std::chrono::milliseconds limit, int* code = nullptr) {
    int status = 0;
    const bool done = waitUntil([&] { return waitpid(child, &status, WNOHANG) == child; }, limit);
    if (done && code) *code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    return done;
}

static bool sendAll(HostSerialPort& port, const std::vector<uint8_t>& bytes, size_t& sent) {
    if (sent < bytes.size()) sent += port.write({bytes.data() + sent, std::min<size_t>(bytes.size() - sent, 512)});
    return sent == bytes.size();
}

int main() {
    const fs::path directory = fs::temp_directory_path() / ("lasecsimul-vport-" + std::to_string(getpid()));
    setenv("LASECSIMUL_VIRTUAL_PORT_DIR", directory.c_str(), 1);
    std::setvbuf(stdout, nullptr, _IONBF, 0);

    HostSerialPort simulation;
    check(!simulation.open("COM3", 9600, 8, HostSerialPort::Parity::None, 1), "sem a porta criada, COM3 nao abre");
    check(simulation.error().find("crie-a como porta virtual") != std::string::npos, "e o erro diz o que fazer: " + simulation.error());

    const pid_t port = startPort("COM3");
    check(waitUntil([&] { return fs::exists(directory / "COM3"); }, 5s), "a porta COM3 aparece");
    int code = 0;
    check(exited(startPort("COM3"), 5s, &code) && code == 1, "criar de novo a mesma porta e' recusado");
    check(exited(startPort("../COM4"), 5s, &code) && code == 1, "nome com caminho e' recusado");
    check(exited(startPort("LSIM_COM4"), 5s, &code) && code == 1, "o prefixo da ponta oculta e' reservado");

    check(simulation.open("COM3", 9600, 8, HostSerialPort::Parity::None, 1), "a simulacao abre COM3 " + simulation.error());
    const int program = open((directory / "COM3").c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
    check(program >= 0 && isatty(program), "o outro programa abre COM3 como porta serial");
    termios tty{};
    check(tcgetattr(program, &tty) == 0 && cfsetispeed(&tty, B9600) == 0 && cfsetospeed(&tty, B9600) == 0 &&
              tcsetattr(program, TCSANOW, &tty) == 0, "e configura 9600 bps");

    // Todos os valores de byte, nos dois sentidos: nada traduzido, nada ecoado.
    std::vector<uint8_t> every(256);
    std::iota(every.begin(), every.end(), uint8_t{0});
    std::vector<uint8_t> received;
    check(write(program, every.data(), every.size()) == 256, "programa envia 256 bytes");
    check(waitUntil([&] {
        uint8_t buffer[64];
        const size_t got = simulation.read(buffer, sizeof buffer);
        received.insert(received.end(), buffer, buffer + got);
        return received.size() >= 256;
    }, 3s) && received == every, "a simulacao recebe os 256 bytes iguais");
    uint8_t echo = 0;
    std::this_thread::sleep_for(50ms);
    check(read(program, &echo, 1) < 0, "sem eco para o programa");

    // Rajada muito maior que o buffer do sistema, com leitor lento: nada se perde.
    std::vector<uint8_t> burst(200'000);
    for (size_t i = 0; i < burst.size(); ++i) burst[i] = static_cast<uint8_t>(i * 31 + i / 251);
    received.clear();
    size_t sent = 0;
    check(waitUntil([&] {
        sendAll(simulation, burst, sent);
        uint8_t buffer[256];
        const ssize_t got = read(program, buffer, sizeof buffer);
        if (got > 0) received.insert(received.end(), buffer, buffer + got);
        return received.size() >= burst.size();
    }, 30s) && received == burst, "rajada de 200 KB chega inteira (" + std::to_string(received.size()) + " bytes)");

    // A simulacao para e volta: o programa continua conectado na mesma porta.
    simulation.close();
    check(simulation.open("COM3", 1200, 8, HostSerialPort::Parity::Odd, 1), "a simulacao reabre a porta");
    const uint8_t hello[] = {'o', 'i'};
    check(simulation.write(hello) == 2, "e escreve");
    uint8_t answer[2] = {};
    check(waitUntil([&] { return read(program, answer, 2) == 2; }, 3s) && answer[0] == 'o' && answer[1] == 'i',
          "o programa, que nao fechou a porta, recebe");

    // Sem ninguem lendo, a simulacao nao trava: o que sobra e' descartado.
    close(program);
    size_t accepted = 0;
    const std::vector<uint8_t> noise(512, 0x55);
    waitUntil([&] { accepted += simulation.write(noise); return false; }, 3s);
    check(accepted > 16 * 1024, "sem leitor, a escrita continua (" + std::to_string(accepted) + " bytes)");

    // Remover a porta = apagar o link.
    fs::remove(directory / "COM3");
    check(exited(port, 5s, &code) && code == 0, "apagar o link encerra a porta");
    check(!fs::exists(fs::symlink_status(directory / "LSIM_COM3")), "e a ponta da simulacao some");

    // Encerramento por sinal tambem limpa; processo morto nao impede criar de novo.
    const pid_t terminated = startPort("COM5");
    waitUntil([&] { return fs::exists(directory / "COM5"); }, 5s);
    kill(terminated, SIGTERM);
    check(exited(terminated, 5s, &code) && code == 0 && !fs::exists(fs::symlink_status(directory / "COM5")), "SIGTERM encerra e limpa");
    const pid_t killed = startPort("COM6");
    waitUntil([&] { return fs::exists(directory / "COM6"); }, 5s);
    kill(killed, SIGKILL);
    exited(killed, 5s);
    const pid_t replacement = startPort("COM6");
    check(waitUntil([&] { return fs::exists(directory / "COM6"); }, 5s), "a porta de um processo morto e' recriada");
    kill(replacement, SIGTERM);
    exited(replacement, 5s);

    std::error_code ignored;
    fs::remove_all(directory, ignored);
    std::printf(failures ? "%d FALHA(S)\n" : "Todos os testes da porta serial virtual passaram.\n", failures);
    return failures ? 1 : 0;
}
