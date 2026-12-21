/**
 * CoreBootstrapTest — testes de bootstrap headless do processo Core.
 *
 * Sem framework de testes externo: usa assert() + código de saída 1 em falha.
 * Executa em CI sem VSCode.
 */
#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <thread>
#include <string>
#include <vector>

#include "app/CoreApplication.hpp"
#include "ipc/IpcServer.hpp"
#include "ipc/Protocol.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "session/SimulationSession.hpp"

// ── helpers de socket para o lado cliente dos testes ─────────────────────────

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>

static void* clientConnect(const std::string& name) {
    const std::string path = "\\\\.\\pipe\\" + name;
    for (int i = 0; i < 40; ++i) {
        HANDLE h = CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                               0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) return h;
        Sleep(100);
    }
    return INVALID_HANDLE_VALUE;
}
static bool clientWriteLine(void* h, const std::string& line) {
    const std::string msg = line + "\n";
    DWORD n = 0;
    return WriteFile(static_cast<HANDLE>(h), msg.data(), (DWORD)msg.size(), &n, nullptr) == TRUE;
}
static std::string clientReadLine(void* h) {
    std::string result;
    char ch; DWORD n;
    while (ReadFile(static_cast<HANDLE>(h), &ch, 1, &n, nullptr) && n > 0) {
        if (ch == '\n') break;
        result += ch;
    }
    return result;
}
static void clientClose(void* h) { CloseHandle(static_cast<HANDLE>(h)); }

#else
#  include <sys/socket.h>
#  include <sys/un.h>
#  include <unistd.h>
#  include <cerrno>

static std::string sockPath(const std::string& name) {
    const char* tmp = getenv("TMPDIR");
    if (!tmp || !tmp[0]) tmp = "/tmp";
    return std::string(tmp) + "/" + name + ".sock";
}
static int clientConnect(const std::string& name) {
    for (int i = 0; i < 40; ++i) {
        int fd = socket(AF_UNIX, SOCK_STREAM, 0);
        struct sockaddr_un addr = {};
        addr.sun_family = AF_UNIX;
        std::strncpy(addr.sun_path, sockPath(name).c_str(), sizeof(addr.sun_path) - 1);
        if (connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) == 0) return fd;
        close(fd);
        usleep(100'000); // 100 ms
    }
    return -1;
}
static bool clientWriteLine(int fd, const std::string& line) {
    const std::string msg = line + "\n";
    return write(fd, msg.data(), msg.size()) == static_cast<ssize_t>(msg.size());
}
static std::string clientReadLine(int fd) {
    std::string result;
    char ch;
    while (read(fd, &ch, 1) == 1) {
        if (ch == '\n') break;
        result += ch;
    }
    return result;
}
static void clientClose(int fd) { close(fd); }
#endif

// ── Nlohmann para parse de resposta no cliente de teste ──────────────────────
#include <nlohmann/json.hpp>

// ── testes ────────────────────────────────────────────────────────────────────

static int failures = 0;

#define TEST_ASSERT(expr, msg) \
    do { \
        if (!(expr)) { \
            std::fprintf(stderr, "  FALHOU: %s — %s\n", msg, #expr); \
            failures++; \
        } else { \
            std::fprintf(stderr, "  OK: %s\n", msg); \
        } \
    } while (false)

#if defined(_WIN32)
static constexpr const char* kTestPlatformKey = "win32-x64";
#elif defined(__APPLE__)
static constexpr const char* kTestPlatformKey = "darwin-universal";
#else
static constexpr const char* kTestPlatformKey = "linux-x64";
#endif

static std::filesystem::path uniqueTempPath(const char* stem) {
    return std::filesystem::temp_directory_path()
           / (std::string(stem) + "-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
}

static std::filesystem::path createRequiresRestartLibraryFixture() {
#ifndef DEVICES_LIBRARY_JSON_PATH
    return {};
#else
    const std::filesystem::path sourceLibraryPath = DEVICES_LIBRARY_JSON_PATH;
    const std::filesystem::path devicesRoot = sourceLibraryPath.parent_path();
    const std::filesystem::path tempDir = uniqueTempPath("lasecsimul-setproperty-restart");
    std::filesystem::create_directories(tempDir / "example-blinker");

    const auto absolutizeNativeEntry = [](const std::filesystem::path& manifestPath, nlohmann::json& manifest) -> bool {
        if (!manifest.contains("nativeEntry") || !manifest["nativeEntry"].contains(kTestPlatformKey)) return false;
        const std::filesystem::path binaryPath =
            std::filesystem::absolute(manifestPath.parent_path() / manifest["nativeEntry"][kTestPlatformKey].get<std::string>());
        if (!std::filesystem::exists(binaryPath)) return false;
        manifest["nativeEntry"][kTestPlatformKey] = binaryPath.string();
        return true;
    };

    const std::filesystem::path blinkerSourceManifest = devicesRoot / "example-blinker" / "device.lsdevice";
    if (!std::filesystem::exists(blinkerSourceManifest)) return {};

    nlohmann::json blinkerManifest;
    {
        std::ifstream input(blinkerSourceManifest);
        if (!input) return {};
        input >> blinkerManifest;
    }
    if (!absolutizeNativeEntry(blinkerSourceManifest, blinkerManifest)) {
        return {};
    }

    blinkerManifest["typeId"] = "example.blinker.requires_restart";
    blinkerManifest["properties"][0]["requiresRestart"] = true;

    const std::filesystem::path blinkerManifestOut = tempDir / "example-blinker" / "device.lsdevice";
    const std::filesystem::path libraryOut = tempDir / "library.json";

    {
        std::ofstream manifestFile(blinkerManifestOut);
        manifestFile << blinkerManifest.dump(2);
    }
    const nlohmann::json library = {
        {"schemaVersion", 1},
        {"publisher", "test"},
        {"version", "0.0.0"},
        {"devices", {{{"typeId", "example.blinker.requires_restart"}, {"manifest", "example-blinker/device.lsdevice"}}}},
    };
    std::ofstream libraryFile(libraryOut);
    libraryFile << library.dump(2);
    return libraryOut;
#endif
}

// Teste 1: SimulationSession cria vazia
static void testSessionCreatesEmpty() {
    std::fprintf(stderr, "\n[T1] Sessão vazia é criada sem erros\n");
    lasecsimul::plugins::GlobalPluginCache cache;
    lasecsimul::session::SimulationSession session(cache);
    // Se chegou aqui sem exceção, ok
    TEST_ASSERT(true, "SimulationSession criada sem exceção");
}

// Teste 2: Core inicia headless (CoreApplication constrói sem travar)
static void testCoreApplicationConstructs() {
    std::fprintf(stderr, "\n[T2] CoreApplication constrói sem VSCode\n");
    // Usamos um nome de pipe fictício; run() não é chamado neste teste
    lasecsimul::app::CoreApplication app({"test-construct-only"});
    TEST_ASSERT(true, "CoreApplication construída sem exceção");
}

// Teste 3: Core aceita hello e responde com protocolVersion correto
static void testCoreAcceptsHello() {
    std::fprintf(stderr, "\n[T3] Core aceita 'hello' e retorna protocolVersion\n");

    const std::string pipeName = "lasecsimul-bootstrap-test-hello";

    // Corre o servidor numa thread separada
    int serverResult = -1;
    std::thread serverThread([&] {
        lasecsimul::app::CoreApplication app({pipeName});
        serverResult = app.run();
    });

    // Cliente de teste
#ifdef _WIN32
    void* conn = clientConnect(pipeName);
    TEST_ASSERT(conn != INVALID_HANDLE_VALUE, "cliente conectou ao pipe");
#else
    int conn = clientConnect(pipeName);
    TEST_ASSERT(conn >= 0, "cliente conectou ao socket");
#endif

    if (
#ifdef _WIN32
        conn != INVALID_HANDLE_VALUE
#else
        conn >= 0
#endif
    ) {
        // Envia hello
        const nlohmann::json req = {
            {"id", "1"}, {"type", "hello"},
            {"payload", {{"clientVersion", "0.1.0"}}},
            {"protocolVersion", lasecsimul::ipc::PROTOCOL_VERSION}
        };
        clientWriteLine(conn, req.dump());

        // Lê resposta
        const std::string rawResp = clientReadLine(conn);
        try {
            auto resp = nlohmann::json::parse(rawResp);
            TEST_ASSERT(resp.value("ok", false), "resposta hello ok == true");
            TEST_ASSERT(resp.contains("payload"), "resposta hello contém payload");
            TEST_ASSERT(resp["payload"].value("protocolVersion", -1) == lasecsimul::ipc::PROTOCOL_VERSION,
                        "protocolVersion correto na resposta hello");
            TEST_ASSERT(!resp["payload"].value("serverVersion", std::string{}).empty(),
                        "hello informa a versão de build do Core");
        } catch (...) {
            TEST_ASSERT(false, "resposta hello é JSON válido");
        }

        // Envia shutdown para encerrar o servidor
        const nlohmann::json shutdownReq = {
            {"id", "2"}, {"type", "shutdown"},
            {"payload", nlohmann::json::object()},
            {"protocolVersion", lasecsimul::ipc::PROTOCOL_VERSION}
        };
        clientWriteLine(conn, shutdownReq.dump());
        clientReadLine(conn); // aguarda resposta
        clientClose(conn);
    }

    serverThread.join();
    TEST_ASSERT(serverResult == 0, "servidor encerrou com código 0 (shutdown limpo)");
}

// Teste 4b: getComponentState via IPC devolve os bytes opacos de getState() de uma instância real —
// mecanismo genérico (não específico de um tipo), usado pela Extension pra ler de volta qualquer
// valor calculado (built-in ou plugin, ex: voltímetro — ver .spec/archive/legacy-v2/lasecsimul.spec).
static void testGetComponentStateOverIpc() {
    std::fprintf(stderr, "\n[T4b] 'getComponentState' via IPC devolve o estado opaco de uma instância real\n");

    const std::string pipeName = "lasecsimul-bootstrap-test-state";
    int serverResult = -1;
    std::thread serverThread([&] {
        lasecsimul::app::CoreApplication app({pipeName});
        serverResult = app.run();
    });

#ifdef _WIN32
    void* conn = clientConnect(pipeName);
    TEST_ASSERT(conn != INVALID_HANDLE_VALUE, "cliente conectou");
#else
    int conn = clientConnect(pipeName);
    TEST_ASSERT(conn >= 0, "cliente conectou");
#endif

    if (
#ifdef _WIN32
        conn != INVALID_HANDLE_VALUE
#else
        conn >= 0
#endif
    ) {
        int nextId = 1;
        auto send = [&](const std::string& type, const nlohmann::json& payload) -> nlohmann::json {
            const nlohmann::json req = {{"id", std::to_string(nextId++)},
                                         {"type", type},
                                         {"payload", payload},
                                         {"protocolVersion", lasecsimul::ipc::PROTOCOL_VERSION}};
            clientWriteLine(conn, req.dump());
            return nlohmann::json::parse(clientReadLine(conn));
        };

        send("hello", {{"clientVersion", "0.1.0"}});

        // Capacitor built-in: getState() devolve 8 bytes (a tensão interna, double), 0.0 recém-criado
        // — escolhido por já ter getState/setState reais, sem depender de nenhum plugin pra este teste.
        const std::string cap = send("addComponent", {{"typeId", "passive.capacitor"}, {"properties", {{"capacitance", 1e-6}}}})["payload"]["instanceId"];

        const nlohmann::json stateResp = send("getComponentState", {{"instanceId", cap}});
        TEST_ASSERT(stateResp.value("ok", false), "getComponentState responde ok para instância válida");
        const std::string stateHex = stateResp["payload"].value("stateHex", std::string{});
        TEST_ASSERT(stateHex.size() == 16, "stateHex tem 16 hex chars (8 bytes de double)");

        double decoded = -1.0;
        if (stateHex.size() == 16) {
            uint8_t bytes[8];
            for (int i = 0; i < 8; ++i) {
                const auto hexNibble = [](char c) -> int {
                    return (c >= '0' && c <= '9') ? c - '0' : (c - 'a' + 10);
                };
                bytes[i] = static_cast<uint8_t>((hexNibble(stateHex[i * 2]) << 4) | hexNibble(stateHex[i * 2 + 1]));
            }
            std::memcpy(&decoded, bytes, sizeof(decoded));
        }
        TEST_ASSERT(decoded == 0.0, "estado decodificado do capacitor recém-criado é 0.0V");

        const nlohmann::json badInstance = send("getComponentState", {{"instanceId", "999"}});
        TEST_ASSERT(!badInstance.value("ok", true), "getComponentState com instanceId inválido reporta erro, não trava o Core");

        send("removeComponent", {{"instanceId", cap}});
        const nlohmann::json afterRemove = send("getComponentState", {{"instanceId", cap}});
        TEST_ASSERT(!afterRemove.value("ok", true), "getComponentState de instância removida reporta erro, não trava o Core");

        send("shutdown", nlohmann::json::object());
        clientClose(conn);
    }

    serverThread.join();
    TEST_ASSERT(serverResult == 0, "servidor encerrou com codigo 0 apos shutdown");
}

// Teste 4b2: getNodeVoltage via IPC resolve um divisor resistivo de ponta a ponta -- usado pela
// Extension pra colorir/animar fios na Webview (ver .spec/archive/legacy-v2/lasecsimul.spec e ConnectorLine do SimulIDE).
static void testGetNodeVoltageOverIpc() {
    std::fprintf(stderr, "\n[T4b2] 'getNodeVoltage' via IPC resolve divisor resistivo (10V/1k/1k)\n");

    const std::string pipeName = "lasecsimul-bootstrap-test-nodevoltage";
    int serverResult = -1;
    std::thread serverThread([&] {
        lasecsimul::app::CoreApplication app({pipeName});
        serverResult = app.run();
    });

#ifdef _WIN32
    void* conn = clientConnect(pipeName);
    TEST_ASSERT(conn != INVALID_HANDLE_VALUE, "cliente conectou");
#else
    int conn = clientConnect(pipeName);
    TEST_ASSERT(conn >= 0, "cliente conectou");
#endif

    if (
#ifdef _WIN32
        conn != INVALID_HANDLE_VALUE
#else
        conn >= 0
#endif
    ) {
        int nextId = 1;
        auto send = [&](const std::string& type, const nlohmann::json& payload) -> nlohmann::json {
            const nlohmann::json req = {{"id", std::to_string(nextId++)},
                                         {"type", type},
                                         {"payload", payload},
                                         {"protocolVersion", lasecsimul::ipc::PROTOCOL_VERSION}};
            clientWriteLine(conn, req.dump());
            return nlohmann::json::parse(clientReadLine(conn));
        };

        send("hello", {{"clientVersion", "0.1.0"}});

        const std::string source = send("addComponent", {{"typeId", "sources.dc_voltage"}, {"properties", {{"voltage", 10.0}}}})["payload"]["instanceId"];
        const std::string r1 = send("addComponent", {{"typeId", "passive.resistor"}, {"properties", {{"resistance", 1000.0}}}})["payload"]["instanceId"];
        const std::string r2 = send("addComponent", {{"typeId", "passive.resistor"}, {"properties", {{"resistance", 1000.0}}}})["payload"]["instanceId"];
        const std::string ground = send("addComponent", {{"typeId", "other.ground"}, {"properties", nlohmann::json::object()}})["payload"]["instanceId"];

        send("connectWire", {{"from", {{"componentId", source}, {"pinId", "p1"}}}, {"to", {{"componentId", r1}, {"pinId", "p1"}}}});
        send("connectWire", {{"from", {{"componentId", r1}, {"pinId", "p2"}}}, {"to", {{"componentId", r2}, {"pinId", "p1"}}}});
        send("connectWire", {{"from", {{"componentId", r2}, {"pinId", "p2"}}}, {"to", {{"componentId", source}, {"pinId", "p2"}}}});
        send("connectWire", {{"from", {{"componentId", source}, {"pinId", "p2"}}}, {"to", {{"componentId", ground}, {"pinId", "pin"}}}});

        send("start", nlohmann::json::object());

        double lastVoltage = -1.0;
        bool stabilized = false;
        for (int attempt = 0; attempt < 100 && !stabilized; ++attempt) {
            const nlohmann::json resp = send("getNodeVoltage", {{"instanceId", r1}, {"pinId", "p2"}});
            if (resp.value("ok", false)) {
                lastVoltage = resp["payload"].value("voltage", -1.0);
                if (std::abs(lastVoltage - 5.0) < 1e-3) stabilized = true;
            }
            if (!stabilized) std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        TEST_ASSERT(stabilized, "tensao no ponto medio do divisor converge para 5V via getNodeVoltage");
        std::fprintf(stderr, "  [info] ultima tensao lida: %.6f\n", lastVoltage);

        const nlohmann::json badPin = send("getNodeVoltage", {{"instanceId", r1}, {"pinId", "pin-que-nao-existe"}});
        TEST_ASSERT(!badPin.value("ok", true), "getNodeVoltage com pino invalido reporta erro, nao trava o Core");

        send("stop", nlohmann::json::object());
        send("shutdown", nlohmann::json::object());
        clientClose(conn);
    }

    serverThread.join();
    TEST_ASSERT(serverResult == 0, "servidor encerrou com codigo 0 apos shutdown");
}

// Teste 4b3: getComponentCurrent via IPC (opção de baixo custo do plano de leitura de corrente --
// sem incógnita nova na matriz, lida sob demanda do estado cacheado na última stamp()). Mesmo
// divisor resistivo de testGetNodeVoltageOverIpc.
static void testGetComponentCurrentOverIpc() {
    std::fprintf(stderr, "\n[T4b3] 'getComponentCurrent' via IPC mede a corrente de um resistor (10V/1k/1k)\n");

    const std::string pipeName = "lasecsimul-bootstrap-test-current";
    lasecsimul::app::CoreApplication app({pipeName});
    int serverResult = -1;
    std::thread serverThread([&] { serverResult = app.run(); });

#ifdef _WIN32
    void* conn = clientConnect(pipeName);
    TEST_ASSERT(conn != INVALID_HANDLE_VALUE, "cliente conectou");
#else
    int conn = clientConnect(pipeName);
    TEST_ASSERT(conn >= 0, "cliente conectou");
#endif

    if (
#ifdef _WIN32
        conn != INVALID_HANDLE_VALUE
#else
        conn >= 0
#endif
    ) {
        int nextId = 1;
        auto send = [&](const std::string& type, const nlohmann::json& payload) -> nlohmann::json {
            const nlohmann::json req = {{"id", std::to_string(nextId++)},
                                         {"type", type},
                                         {"payload", payload},
                                         {"protocolVersion", lasecsimul::ipc::PROTOCOL_VERSION}};
            clientWriteLine(conn, req.dump());
            return nlohmann::json::parse(clientReadLine(conn));
        };

        send("hello", {{"clientVersion", "0.1.0"}});

        const std::string source = send("addComponent", {{"typeId", "sources.dc_voltage"}, {"properties", {{"voltage", 10.0}}}})["payload"]["instanceId"];
        const std::string r1 = send("addComponent", {{"typeId", "passive.resistor"}, {"properties", {{"resistance", 1000.0}}}})["payload"]["instanceId"];
        const std::string r2 = send("addComponent", {{"typeId", "passive.resistor"}, {"properties", {{"resistance", 1000.0}}}})["payload"]["instanceId"];
        const std::string ground = send("addComponent", {{"typeId", "other.ground"}, {"properties", nlohmann::json::object()}})["payload"]["instanceId"];

        send("connectWire", {{"from", {{"componentId", source}, {"pinId", "p1"}}}, {"to", {{"componentId", r1}, {"pinId", "p1"}}}});
        send("connectWire", {{"from", {{"componentId", r1}, {"pinId", "p2"}}}, {"to", {{"componentId", r2}, {"pinId", "p1"}}}});
        send("connectWire", {{"from", {{"componentId", r2}, {"pinId", "p2"}}}, {"to", {{"componentId", source}, {"pinId", "p2"}}}});
        send("connectWire", {{"from", {{"componentId", source}, {"pinId", "p2"}}}, {"to", {{"componentId", ground}, {"pinId", "pin"}}}});

        send("start", nlohmann::json::object());

        double lastCurrent = -1.0;
        bool stabilized = false;
        for (int attempt = 0; attempt < 100 && !stabilized; ++attempt) {
            const nlohmann::json resp = send("getComponentCurrent", {{"instanceId", r1}});
            if (resp.value("ok", false) && resp["payload"].value("hasCurrent", false)) {
                lastCurrent = resp["payload"].value("current", -1.0);
                if (std::abs(lastCurrent - 0.005) < 1e-4) stabilized = true;
            }
            if (!stabilized) std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        TEST_ASSERT(stabilized, "corrente do resistor r1 converge para 5mA (10V/2k) via getComponentCurrent");
        std::fprintf(stderr, "  [info] ultima corrente lida: %.6f\n", lastCurrent);

        // Achado 2026-09-29: a leitura usava trySynchronized() e respondia "sem corrente" sempre
        // que a worker segurava Scheduler::m_mutex (com a simulação livre, quase sempre). Com o
        // mutex ocupado por outra thread, a corrente do último passo estável continua disponível.
        std::atomic<bool> holding{false};
        std::atomic<bool> release{false};
        std::thread holder([&] {
            app.sessionForTesting().scheduler().synchronized([&] {
                holding.store(true, std::memory_order_release);
                while (!release.load(std::memory_order_acquire)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            });
        });
        for (int attempt = 0; attempt < 2000 && !holding.load(std::memory_order_acquire); ++attempt) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        const nlohmann::json heldResp = send("getComponentCurrent", {{"instanceId", r1}});
        release.store(true, std::memory_order_release);
        holder.join();
        TEST_ASSERT(holding.load(), "thread auxiliar segurou Scheduler::m_mutex");
        TEST_ASSERT(heldResp.value("ok", false) && heldResp["payload"].value("hasCurrent", false) &&
                        std::abs(heldResp["payload"].value("current", -1.0) - 0.005) < 1e-4,
                    "getComponentCurrent devolve a corrente publicada mesmo com o mutex do Scheduler ocupado");

        const nlohmann::json groundResp = send("getComponentCurrent", {{"instanceId", ground}});
        TEST_ASSERT(groundResp.value("ok", false) && !groundResp["payload"].value("hasCurrent", true),
                    "Ground nao implementa current() -- hasCurrent=false, nunca erro");

        const nlohmann::json badId = send("getComponentCurrent", {{"instanceId", "99999"}});
        TEST_ASSERT(badId.value("ok", false) && !badId["payload"].value("hasCurrent", true),
                    "instanceId invalido devolve hasCurrent=false, nao trava o Core");

        send("stop", nlohmann::json::object());
        send("shutdown", nlohmann::json::object());
        clientClose(conn);
    }

    serverThread.join();
    TEST_ASSERT(serverResult == 0, "servidor encerrou com codigo 0 apos shutdown");
}

// Teste 4b4: 'registerAdhocSubcircuit' via IPC registra UM .lssubcircuit avulso (sem library.json) e
// addComponent com o typeId resultante expande normalmente -- prova o verbo IPC usado pelo bloco
// genérico de subcircuito por caminho (ver .spec/archive/legacy-v2/lasecsimul-subcircuits.spec seção 9). Mesmo
// "divisor_5v" sintético de subcircuit_test.cpp, mas escrito num arquivo real e registrado pela
// via IPC em vez de SubcircuitRegistry::registerDefinition() direto.
static void testRegisterAdhocSubcircuitOverIpc() {
    std::fprintf(stderr, "\n[T4b4] 'registerAdhocSubcircuit' via IPC registra .lssubcircuit avulso e expande via addComponent\n");

    const std::filesystem::path manifestPath = uniqueTempPath("lasecsimul-adhoc-divisor");
    {
        std::ofstream manifestFile(manifestPath);
        manifestFile << nlohmann::json{
            {"schemaVersion", 3},
            {"typeId", "subcircuits.divisor_5v_adhoc"},
            {"name", "Divisor 5V avulso (teste IPC)"},
            {"components", {
                {{"id", "r1"}, {"typeId", "passive.resistor"}, {"properties", {{"resistance", 1000}}}},
                {{"id", "r2"}, {"typeId", "passive.resistor"}, {"properties", {{"resistance", 1000}}}},
                {{"id", "tunnel_in"}, {"typeId", "connectors.tunnel"}, {"properties", {{"name", "VIN"}}}},
                {{"id", "tunnel_out"}, {"typeId", "connectors.tunnel"}, {"properties", {{"name", "VOUT"}}}},
                {{"id", "tunnel_gnd"}, {"typeId", "connectors.tunnel"}, {"properties", {{"name", "GND"}}}},
            }},
            {"wires", {
                {{"from", {{"componentId", "tunnel_in"}, {"pinId", "pin"}}}, {"to", {{"componentId", "r1"}, {"pinId", "p1"}}}},
                {{"from", {{"componentId", "r1"}, {"pinId", "p2"}}}, {"to", {{"componentId", "r2"}, {"pinId", "p1"}}}},
                {{"from", {{"componentId", "r1"}, {"pinId", "p2"}}}, {"to", {{"componentId", "tunnel_out"}, {"pinId", "pin"}}}},
                {{"from", {{"componentId", "r2"}, {"pinId", "p2"}}}, {"to", {{"componentId", "tunnel_gnd"}, {"pinId", "pin"}}}},
            }},
            {"interface", {
                {{"pinId", "VIN"}, {"label", "Entrada"}, {"internalTunnel", "VIN"}},
                {{"pinId", "VOUT"}, {"label", "Saída"}, {"internalTunnel", "VOUT"}},
                {{"pinId", "GND"}, {"label", "Terra"}, {"internalTunnel", "GND"}},
            }},
            {"symbol", {
                {"width", 60},
                {"height", 48},
                {"pins", {
                    {{"id", "VIN"}, {"x", -30}, {"y", -12}, {"side", "left"}},
                    {{"id", "VOUT"}, {"x", 30}, {"y", 0}, {"side", "right"}},
                    {{"id", "GND"}, {"x", 0}, {"y", 24}, {"side", "bottom"}},
                }},
            }},
            {"exposedComponents", nlohmann::json::array()},
        }.dump(2);
    }
    const std::filesystem::path invalidSchemaPath = uniqueTempPath("lasecsimul-adhoc-invalid-schema");
    {
        std::ofstream manifestFile(invalidSchemaPath);
        manifestFile << nlohmann::json{
            {"schemaVersion", 999},
            {"typeId", "subcircuits.invalid_schema"},
            {"components", nlohmann::json::array()},
            {"wires", nlohmann::json::array()},
            {"interface", nlohmann::json::array()},
        }.dump(2);
    }
    const std::filesystem::path duplicateManifestPath = uniqueTempPath("lasecsimul-adhoc-divisor-duplicate");
    {
        std::ofstream manifestFile(duplicateManifestPath);
        manifestFile << nlohmann::json{
            {"schemaVersion", 3},
            {"typeId", "subcircuits.divisor_5v_adhoc"},
            {"name", "Duplicado em outro arquivo"},
            {"components", {
                {{"id", "tunnel_in"}, {"typeId", "connectors.tunnel"}, {"properties", {{"name", "VIN"}}}},
            }},
            {"wires", nlohmann::json::array()},
            {"interface", {
                {{"pinId", "VIN"}, {"label", "Entrada"}, {"internalTunnel", "VIN"}},
            }},
            {"exposedComponents", nlohmann::json::array()},
        }.dump(2);
    }

    const std::string pipeName = "lasecsimul-bootstrap-test-adhoc-subcircuit";
    int serverResult = -1;
    std::thread serverThread([&] {
        lasecsimul::app::CoreApplication app({pipeName});
        serverResult = app.run();
    });

#ifdef _WIN32
    void* conn = clientConnect(pipeName);
    TEST_ASSERT(conn != INVALID_HANDLE_VALUE, "cliente conectou");
#else
    int conn = clientConnect(pipeName);
    TEST_ASSERT(conn >= 0, "cliente conectou");
#endif

    if (
#ifdef _WIN32
        conn != INVALID_HANDLE_VALUE
#else
        conn >= 0
#endif
    ) {
        int nextId = 1;
        auto send = [&](const std::string& type, const nlohmann::json& payload) -> nlohmann::json {
            const nlohmann::json req = {{"id", std::to_string(nextId++)},
                                         {"type", type},
                                         {"payload", payload},
                                         {"protocolVersion", lasecsimul::ipc::PROTOCOL_VERSION}};
            clientWriteLine(conn, req.dump());
            return nlohmann::json::parse(clientReadLine(conn));
        };

        send("hello", {{"clientVersion", "0.1.0"}});

        const nlohmann::json missingResp = send("registerAdhocSubcircuit", {{"path", (manifestPath.string() + "-nao-existe")}});
        TEST_ASSERT(!missingResp.value("ok", true), "registerAdhocSubcircuit com caminho inexistente reporta erro, nao trava o Core");
        const nlohmann::json invalidSchemaResp = send("registerAdhocSubcircuit", {{"path", invalidSchemaPath.string()}});
        TEST_ASSERT(!invalidSchemaResp.value("ok", true), "registerAdhocSubcircuit rejeita schemaVersion invalido");

        const nlohmann::json registerResp = send("registerAdhocSubcircuit", {{"path", manifestPath.string()}});
        TEST_ASSERT(registerResp.value("ok", false), "registerAdhocSubcircuit aceita o .lssubcircuit avulso");
        const std::string typeId = registerResp["payload"].value("typeId", std::string{});
        TEST_ASSERT(typeId == "subcircuits.divisor_5v_adhoc", "typeId devolvido bate com o declarado no manifesto");
        TEST_ASSERT(registerResp["payload"].value("status", std::string{}) == "registered", "payload informa status registered no primeiro carregamento");
        TEST_ASSERT(registerResp["payload"].value("pinCount", 0) == 3, "payload informa pinCount derivado da interface");
        TEST_ASSERT(registerResp["payload"].contains("interface") && registerResp["payload"]["interface"].size() == 3, "payload inclui interface completa");
        TEST_ASSERT(registerResp["payload"].contains("symbol") && registerResp["payload"]["symbol"].contains("pins"), "payload inclui symbol visual");

        const nlohmann::json reloadResp = send("registerAdhocSubcircuit", {{"path", manifestPath.string()}});
        TEST_ASSERT(reloadResp.value("ok", false), "recarregar o mesmo arquivo sem replace e permitido");
        TEST_ASSERT(reloadResp["payload"].value("status", std::string{}) == "reloaded", "payload informa status reloaded no mesmo sourcePath");

        const nlohmann::json duplicateResp = send("registerAdhocSubcircuit", {{"path", duplicateManifestPath.string()}});
        TEST_ASSERT(!duplicateResp.value("ok", true), "typeId duplicado em outro arquivo e rejeitado por padrao");
        const nlohmann::json replaceResp = send("registerAdhocSubcircuit", {{"path", duplicateManifestPath.string()}, {"replace", true}});
        TEST_ASSERT(replaceResp.value("ok", false), "typeId duplicado em outro arquivo so substitui com replace explicito");
        (void)send("registerAdhocSubcircuit", {{"path", manifestPath.string()}, {"replace", true}});

        const nlohmann::json addResp = send("addComponent", {{"typeId", typeId}, {"properties", nlohmann::json::object()}});
        TEST_ASSERT(addResp.value("ok", false), "addComponent com o typeId avulso expande a instância");
        const auto& exposedPins = addResp["payload"]["exposedPins"];
        TEST_ASSERT(exposedPins.size() == 3, "3 pinos expostos (VIN/VOUT/GND)");

        // `exposedPins[label].pinId` é sempre "pin" (o pino real do `connectors.tunnel` interno
        // renomeado) -- "VIN"/"VOUT"/"GND" são só as CHAVES do mapa (o rótulo externo), nunca o
        // pinId de fiação real, mesmo padrão de `esp32_devkitc_subcircuit_test.cpp`.
        const std::string vin = exposedPins["VIN"].value("instanceId", std::string{});
        const std::string vout = exposedPins["VOUT"].value("instanceId", std::string{});
        const std::string gnd = exposedPins["GND"].value("instanceId", std::string{});
        const std::string tunnelPinId = exposedPins["VIN"].value("pinId", std::string{});
        TEST_ASSERT(tunnelPinId == "pin", "pino do tunnel exposto é 'pin' (Tunnel real interno)");

        const std::string source = send("addComponent", {{"typeId", "sources.dc_voltage"}, {"properties", {{"voltage", 10.0}}}})["payload"]["instanceId"];
        const std::string ground = send("addComponent", {{"typeId", "other.ground"}, {"properties", nlohmann::json::object()}})["payload"]["instanceId"];

        send("connectWire", {{"from", {{"componentId", source}, {"pinId", "p1"}}}, {"to", {{"componentId", vin}, {"pinId", "pin"}}}});
        send("connectWire", {{"from", {{"componentId", source}, {"pinId", "p2"}}}, {"to", {{"componentId", ground}, {"pinId", "pin"}}}});
        send("connectWire", {{"from", {{"componentId", gnd}, {"pinId", "pin"}}}, {"to", {{"componentId", ground}, {"pinId", "pin"}}}});

        send("start", nlohmann::json::object());

        double lastVoltage = -1.0;
        bool stabilized = false;
        for (int attempt = 0; attempt < 100 && !stabilized; ++attempt) {
            const nlohmann::json resp = send("getNodeVoltage", {{"instanceId", vout}, {"pinId", "pin"}});
            if (resp.value("ok", false)) {
                lastVoltage = resp["payload"].value("voltage", -1.0);
                if (std::abs(lastVoltage - 5.0) < 1e-3) stabilized = true;
            }
            if (!stabilized) std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        TEST_ASSERT(stabilized, "subcircuito avulso expandido resolve eletricamente (VOUT converge para 5V)");
        std::fprintf(stderr, "  [info] ultima tensao lida: %.6f\n", lastVoltage);

        send("stop", nlohmann::json::object());
        send("shutdown", nlohmann::json::object());
        clientClose(conn);
    }

    serverThread.join();
    TEST_ASSERT(serverResult == 0, "servidor encerrou com codigo 0 apos shutdown");
    std::filesystem::remove(manifestPath);
    std::filesystem::remove(invalidSchemaPath);
    std::filesystem::remove(duplicateManifestPath);
}

// Teste 4b5: um .lssubcircuit com tabela `subsystems` (subsistemas internos, docs/59) registra as
// definicoes internas no espaco de nomes do arquivo antes do principal -- contrato de
// `subsystemModel.ts::flattenExternalSystem`. As conversoes compostas da biblioteca de blocos
// (docs/68) gravam exatamente esta forma nos `.lssubcircuit` da biblioteca.
static nlohmann::json signalTunnel(const std::string& name, bool input) {
    nlohmann::json properties = {{"name", name}, {"pinId", name}, {"direction", input ? "Input" : "Output"}, {"valueType", "Real"}};
    if (input) properties["defaultValue"] = 0;
    return {{"id", name + "-tunnel"}, {"typeId", "connectors.signal_tunnel"}, {"properties", properties}};
}
static nlohmann::json signalWire(const std::string& id, const std::string& fromComponent, const std::string& fromPin,
                                 const std::string& toComponent, const std::string& toPin) {
    return {{"id", id}, {"from", {{"kind", "port"}, {"componentId", fromComponent}, {"pinId", fromPin}}},
            {"to", {{"kind", "port"}, {"componentId", toComponent}, {"pinId", toPin}}}, {"points", nlohmann::json::array()}};
}
static nlohmann::json signalInterface() {
    return nlohmann::json::array({
        {{"pinId", "in"}, {"label", "IN"}, {"internalTunnel", "in"}, {"domain", "signal"}, {"direction", "in"}, {"valueType", "Real"}, {"width", 1}},
        {{"pinId", "out"}, {"label", "OUT"}, {"internalTunnel", "out"}, {"domain", "signal"}, {"direction", "out"}, {"valueType", "Real"}, {"width", 1}},
    });
}

static void testRegisterAdhocSubcircuitWithInternalSubsystemsOverIpc() {
    std::fprintf(stderr, "\n[T4b5] .lssubcircuit com subsistemas internos registra definicoes no espaco do arquivo\n");
    const std::filesystem::path manifestPath = uniqueTempPath("lasecsimul-adhoc-internal-subsystems");
    {
        const nlohmann::json inner = {
            {"typeId", "subsystem.dobro"},
            {"name", "Dobro"},
            {"components", {signalTunnel("in", true), {{"id", "k"}, {"typeId", "sl.gain"}, {"properties", {{"Gain", "2"}}}}, signalTunnel("out", false)}},
            {"topology", {{"revision", 0}, {"nodes", nlohmann::json::array()}, {"conductors", {
                signalWire("w1", "in-tunnel", "value", "k", "in1"), signalWire("w2", "k", "out1", "out-tunnel", "value")}}}},
            {"interface", signalInterface()},
        };
        // `subsystem.quadruplo` usa `subsystem.dobro` (dependencia interna antes do dependente).
        const nlohmann::json outer = {
            {"typeId", "subsystem.quadruplo"},
            {"name", "Quadruplo"},
            {"components", {signalTunnel("in", true),
                            {{"id", "a"}, {"typeId", "subsystem.dobro"}, {"properties", {{"@k.Gain", "2"}}}},
                            {{"id", "b"}, {"typeId", "subsystem.dobro"}, {"properties", nlohmann::json::object()}},
                            signalTunnel("out", false)}},
            {"topology", {{"revision", 0}, {"nodes", nlohmann::json::array()}, {"conductors", {
                signalWire("w1", "in-tunnel", "value", "a", "in"), signalWire("w2", "a", "out", "b", "in"),
                signalWire("w3", "b", "out", "out-tunnel", "value")}}}},
            {"interface", signalInterface()},
        };
        std::ofstream manifestFile(manifestPath);
        manifestFile << nlohmann::json{
            {"schemaVersion", 3},
            {"typeId", "subcircuits.internal_subsystems_adhoc"},
            {"name", "Subsistemas internos (teste IPC)"},
            // Ordem invertida de proposito: o registro ordena por dependencia.
            {"subsystems", {outer, inner}},
            {"components", {signalTunnel("in", true), {{"id", "x4"}, {"typeId", "subsystem.quadruplo"}, {"properties", nlohmann::json::object()}},
                            signalTunnel("out", false)}},
            {"topology", {{"revision", 0}, {"nodes", nlohmann::json::array()}, {"conductors", {
                signalWire("w1", "in-tunnel", "value", "x4", "in"), signalWire("w2", "x4", "out", "out-tunnel", "value")}}}},
            {"interface", signalInterface()},
        }.dump(2);
    }

    const std::string pipeName = "lasecsimul-bootstrap-test-internal-subsystems";
    int serverResult = -1;
    std::thread serverThread([&] {
        lasecsimul::app::CoreApplication app({pipeName});
        serverResult = app.run();
    });
#ifdef _WIN32
    void* conn = clientConnect(pipeName);
    const bool connected = conn != INVALID_HANDLE_VALUE;
#else
    int conn = clientConnect(pipeName);
    const bool connected = conn >= 0;
#endif
    TEST_ASSERT(connected, "cliente conectou");
    if (connected) {
        int nextId = 1;
        auto send = [&](const std::string& type, const nlohmann::json& payload) -> nlohmann::json {
            const nlohmann::json req = {{"id", std::to_string(nextId++)}, {"type", type}, {"payload", payload},
                                        {"protocolVersion", lasecsimul::ipc::PROTOCOL_VERSION}};
            clientWriteLine(conn, req.dump());
            return nlohmann::json::parse(clientReadLine(conn));
        };
        send("hello", {{"clientVersion", "0.1.0"}});
        const nlohmann::json registerResp = send("registerAdhocSubcircuit", {{"path", manifestPath.string()}});
        TEST_ASSERT(registerResp.value("ok", false), "registerAdhocSubcircuit aceita manifesto com subsistemas internos");
        if (!registerResp.value("ok", false)) std::fprintf(stderr, "  [info] %s\n", registerResp.dump().c_str());
        TEST_ASSERT(registerResp["payload"].value("pinCount", 0) == 2, "interface do principal (in/out) preservada");
        const nlohmann::json reloadResp = send("registerAdhocSubcircuit", {{"path", manifestPath.string()}});
        TEST_ASSERT(reloadResp.value("ok", false), "recarregar o mesmo arquivo re-registra as definicoes internas");

        const nlohmann::json addResp = send("addComponent", {{"typeId", "subcircuits.internal_subsystems_adhoc"}, {"properties", nlohmann::json::object()}});
        TEST_ASSERT(addResp.value("ok", false), "addComponent expande principal -> quadruplo -> dobro (tres niveis)");
        if (!addResp.value("ok", false)) std::fprintf(stderr, "  [info] %s\n", addResp.dump().c_str());

        // As definicoes internas nao vazam com o nome curto: so existem como `subsystem.x@<arquivo>`.
        const nlohmann::json leaked = send("addComponent", {{"typeId", "subsystem.dobro"}, {"properties", nlohmann::json::object()}});
        TEST_ASSERT(!leaked.value("ok", true), "subsystem.dobro sem o espaco do arquivo nao e registrado globalmente");
        const nlohmann::json scoped = send("addComponent", {{"typeId", "subsystem.dobro@subcircuits.internal_subsystems_adhoc"}, {"properties", nlohmann::json::object()}});
        TEST_ASSERT(scoped.value("ok", false), "definicao interna registrada como subsystem.dobro@<typeId do arquivo>");

        send("shutdown", nlohmann::json::object());
        clientClose(conn);
    }
    serverThread.join();
    TEST_ASSERT(serverResult == 0, "servidor encerrou com codigo 0 apos shutdown");
    std::filesystem::remove(manifestPath);
}

// Teste 4c.2: componentes complexos refeitos via ABI recebem comandos bit a bit pelo on_event.
static void testSimulideComplexAbiEventsOverIpc() {
    std::fprintf(stderr, "\n[T4c.2] componente complexo SimulIDE via ABI interpreta pinos bit a bit\n");
#ifndef REAL_DEVICES_LIBRARY_JSON_PATH
    std::fprintf(stderr, "  [info] REAL_DEVICES_LIBRARY_JSON_PATH nao definido -- pulando teste.\n");
    TEST_ASSERT(true, "teste pulado sem fixture de devices");
    return;
#else
    const std::filesystem::path libraryPath = REAL_DEVICES_LIBRARY_JSON_PATH;
    const std::filesystem::path hdDll = libraryPath.parent_path() / "simulide-complex" / "build" / kTestPlatformKey / "device.dll";
    if (!std::filesystem::exists(libraryPath) || !std::filesystem::exists(hdDll)) {
        std::fprintf(stderr, "  [info] biblioteca ABI complexa nao encontrada -- pulando teste.\n");
        TEST_ASSERT(true, "teste pulado sem DLL simulide-complex compilado");
        return;
    }

    const std::string pipeName = "lasecsimul-test-complex-abi-" + std::to_string(std::rand());
    lasecsimul::app::CoreApplication app({pipeName});
    int serverResult = -1;
    std::thread serverThread([&] { serverResult = app.run(); });

#ifdef _WIN32
    void* conn = clientConnect(pipeName);
    TEST_ASSERT(conn != INVALID_HANDLE_VALUE, "cliente conectou");
#else
    int conn = clientConnect(pipeName);
    TEST_ASSERT(conn >= 0, "cliente conectou");
#endif

    if (
#ifdef _WIN32
        conn != INVALID_HANDLE_VALUE
#else
        conn >= 0
#endif
    ) {
        int nextId = 1;
        auto send = [&](const std::string& type, const nlohmann::json& payload) -> nlohmann::json {
            const nlohmann::json req = {{"id", std::to_string(nextId++)},
                                         {"type", type},
                                         {"payload", payload},
                                         {"protocolVersion", lasecsimul::ipc::PROTOCOL_VERSION}};
            clientWriteLine(conn, req.dump());
            return nlohmann::json::parse(clientReadLine(conn));
        };
        const auto decodeHex = [](const std::string& hex) {
            std::vector<uint8_t> bytes(hex.size() / 2);
            const auto nibble = [](char c) -> uint8_t {
                if (c >= '0' && c <= '9') return static_cast<uint8_t>(c - '0');
                if (c >= 'A' && c <= 'F') return static_cast<uint8_t>(c - 'A' + 10);
                return static_cast<uint8_t>(c - 'a' + 10);
            };
            for (size_t i = 0; i < bytes.size(); ++i) {
                bytes[i] = static_cast<uint8_t>((nibble(hex[i * 2]) << 4) | nibble(hex[i * 2 + 1]));
            }
            return bytes;
        };

        send("hello", {{"clientVersion", "0.1.0"}});
        TEST_ASSERT(send("loadDeviceLibrary", {{"path", libraryPath.string()}}).value("ok", false),
                    "loadDeviceLibrary registra outputs.hd44780 como plugin ABI");
        const nlohmann::json hdResp = send("addComponent", {{"typeId", "outputs.hd44780"},
                                                             {"properties", {{"rows", 2.0}, {"columns", 16.0}}},
                                                             {"pins", {{{"id", "rs"}}, {{"id", "rw"}}, {{"id", "en"}},
                                                                       {{"id", "d0"}}, {{"id", "d1"}}, {{"id", "d2"}},
                                                                       {{"id", "d3"}}, {{"id", "d4"}}, {{"id", "d5"}},
                                                                       {{"id", "d6"}}, {{"id", "d7"}}}}});
        TEST_ASSERT(hdResp.value("ok", false), "addComponent('outputs.hd44780') usa NativeDeviceProxy");
        const std::string hd = hdResp["payload"]["instanceId"];

        auto setPin = [&](uint32_t pin, uint32_t level) {
            return send("sendComponentEvent", {{"instanceId", hd}, {"tag", 1}, {"a", pin}, {"b", level}, {"c", 0}}).value("ok", false);
        };
        auto writeParallelByte = [&](uint8_t value, bool rs) {
            TEST_ASSERT(setPin(0, rs ? 1u : 0u), "RS entregue ao ABI");
            TEST_ASSERT(setPin(1, 0), "RW em escrita entregue ao ABI");
            for (uint32_t bit = 0; bit < 8; ++bit) {
                TEST_ASSERT(setPin(3 + bit, (value >> bit) & 1u), "bit paralelo entregue ao ABI");
            }
            TEST_ASSERT(setPin(2, 1), "borda de subida EN entregue ao ABI");
            TEST_ASSERT(setPin(2, 0), "borda de descida EN faz latch do byte");
        };

        writeParallelByte(0x0c, false);
        writeParallelByte(65, true);

        const nlohmann::json stateResp = send("getComponentState", {{"instanceId", hd}});
        TEST_ASSERT(stateResp.value("ok", false), "getComponentState retorna RAM do HD44780 ABI");
        const std::vector<uint8_t> state = decodeHex(stateResp["payload"].value("stateHex", std::string{}));
        // ABI v2 (.spec/archive/legacy-v2/lasecsimul-native-devices.spec): header de get_state ganhou um uint32 de
        // versão na frente (header[0]) -- payload (DDRAM) agora começa no byte 36, não 32.
        TEST_ASSERT(state.size() >= 37 && state[36] == 65, "DDRAM[0] contem 'A' apos latches bit a bit");

        const nlohmann::json oledResp = send(
            "addComponent",
            {{"typeId", "outputs.ssd1306"},
             {"properties", {{"width", 128.0}, {"height", 64.0}, {"i2cAddress", 60.0}, {"imageRotated", true}}},
             {"pins", {{{"id", "scl"}}, {{"id", "sda"}}}}});
        TEST_ASSERT(oledResp.value("ok", false), "addComponent('outputs.ssd1306') usa NativeDeviceProxy");
        const std::string oled = oledResp["payload"]["instanceId"];
        auto setOledPin = [&](uint32_t pin, uint32_t level) {
            return send("sendComponentEvent", {{"instanceId", oled}, {"tag", 1}, {"a", pin}, {"b", level}, {"c", 0}})
                .value("ok", false);
        };
        auto oledByte = [&](uint8_t value) {
            for (int bit = 7; bit >= 0; --bit) {
                setOledPin(0, 0);
                setOledPin(1, (value >> bit) & 1u);
                setOledPin(0, 1);
            }
            setOledPin(0, 0);
            setOledPin(1, 1);
            setOledPin(0, 1); // ciclo de ACK
            setOledPin(0, 0);
        };
        auto oledTransaction = [&](uint8_t control, std::initializer_list<uint8_t> bytes) {
            setOledPin(0, 1);
            setOledPin(1, 1);
            setOledPin(1, 0); // START
            oledByte(0x78);    // endereço 0x3c + write
            oledByte(control);
            for (uint8_t byte : bytes) oledByte(byte);
            setOledPin(0, 0);
            setOledPin(1, 0);
            setOledPin(0, 1);
            setOledPin(1, 1); // STOP
        };

        oledTransaction(0x00, {0xaf});
        oledTransaction(0x40, {0x01});
        auto oledState = decodeHex(send("getComponentState", {{"instanceId", oled}})["payload"]
                                       .value("stateHex", std::string{}));
        TEST_ASSERT(oledState.size() == 36 + 128 * 8, "SSD1306 exporta framebuffer visual 128x64 completo");
        TEST_ASSERT(oledState.size() > 36 + 8 * 128 - 1 &&
                        (oledState[36 + 7 * 128 + 127] & 0x80) != 0,
                    "SSD1306 aplica imageRotated/remap visual ao pixel da GDDRAM");

        oledTransaction(0x00, {0xae});
        oledTransaction(0x00, {0xaf});
        oledState = decodeHex(send("getComponentState", {{"instanceId", oled}})["payload"]
                                  .value("stateHex", std::string{}));
        TEST_ASSERT((oledState[36 + 7 * 128 + 127] & 0x80) != 0,
                    "DISPLAYOFF/ON preserva GDDRAM do SSD1306");

        send("shutdown", nlohmann::json::object());
        clientClose(conn);
    }

    serverThread.join();
    TEST_ASSERT(serverResult == 0, "servidor encerrou com codigo 0 apos shutdown");
#endif
}

// Teste 4d: 'getPropertySchemas' devolve o schema rico (grupo/editor/min/unidade) de um built-in
// ANTES de qualquer loadDeviceLibrary, e passa a incluir também o typeId de um plugin DEPOIS de
// carregá-lo -- mesma fonte (ComponentMetadataRegistry) pros dois caminhos, sem distinção no Core.
static void testGetPropertySchemasOverIpc() {
    std::fprintf(stderr, "\n[T4d] 'getPropertySchemas' via IPC devolve schema de built-in e de plugin\n");

    const std::string pipeName = "lasecsimul-bootstrap-test-propschemas";
    int serverResult = -1;
    std::thread serverThread([&] {
        lasecsimul::app::CoreApplication app({pipeName});
        serverResult = app.run();
    });

#ifdef _WIN32
    void* conn = clientConnect(pipeName);
    TEST_ASSERT(conn != INVALID_HANDLE_VALUE, "cliente conectou");
#else
    int conn = clientConnect(pipeName);
    TEST_ASSERT(conn >= 0, "cliente conectou");
#endif

    if (
#ifdef _WIN32
        conn != INVALID_HANDLE_VALUE
#else
        conn >= 0
#endif
    ) {
        int nextId = 1;
        auto send = [&](const std::string& type, const nlohmann::json& payload) -> nlohmann::json {
            const nlohmann::json req = {{"id", std::to_string(nextId++)},
                                         {"type", type},
                                         {"payload", payload},
                                         {"protocolVersion", lasecsimul::ipc::PROTOCOL_VERSION}};
            clientWriteLine(conn, req.dump());
            return nlohmann::json::parse(clientReadLine(conn));
        };

        send("hello", {{"clientVersion", "0.1.0"}});

        const nlohmann::json beforeResp = send("getPropertySchemas", nlohmann::json::object());
        TEST_ASSERT(beforeResp.value("ok", false), "getPropertySchemas responde ok");
        const nlohmann::json& beforeSchemas = beforeResp["payload"]["schemasByTypeId"];
        TEST_ASSERT(beforeSchemas.contains("passive.resistor"), "schema do resistor built-in já existe sem nenhum loadDeviceLibrary");
        TEST_ASSERT(!beforeSchemas.contains("example.blinker"), "example.blinker (plugin) ainda não aparece antes de carregar a library");

        const nlohmann::json& resistorSchema = beforeSchemas["passive.resistor"][0];
        TEST_ASSERT(resistorSchema.value("group", std::string{}) == "Elétrica", "resistor: grupo == Elétrica");
        TEST_ASSERT(resistorSchema.value("editor", std::string{}) == "number", "resistor: editor == number");
        TEST_ASSERT(resistorSchema.value("unit", std::string{}) == "Ω", "resistor: unidade == Ω");
        TEST_ASSERT(resistorSchema.contains("min"), "resistor: min presente");

        // ABI v2 (.spec/archive/legacy-v2/lasecsimul-native-devices.spec) -- readoutFormatByTypeId/interactionKindByTypeId
        // são mapas IRMÃOS aditivos, só aparecem pra quem declarou; resistor não declara nenhum dos dois.
        const nlohmann::json& readoutByTypeId = beforeResp["payload"]["readoutFormatByTypeId"];
        const nlohmann::json& interactionByTypeId = beforeResp["payload"]["interactionKindByTypeId"];
        TEST_ASSERT(!readoutByTypeId.contains("passive.resistor"), "resistor não declara readoutFormat");
        TEST_ASSERT(!interactionByTypeId.contains("passive.resistor"), "resistor não declara interactionKind");

        const nlohmann::json& oscopeReadout = readoutByTypeId["meters.oscope"];
        TEST_ASSERT(oscopeReadout.value("kind", std::string{}) == "channelHistory", "oscope: readout.kind == channelHistory");
        TEST_ASSERT(oscopeReadout.value("channels", 0u) == 4u, "oscope: readout.channels == 4");

        const nlohmann::json& logicAnalyzerReadout = readoutByTypeId["meters.logic_analyzer"];
        TEST_ASSERT(logicAnalyzerReadout.value("kind", std::string{}) == "vectorHistory", "logic_analyzer: readout.kind == vectorHistory");
        TEST_ASSERT(logicAnalyzerReadout.value("channels", 0u) == 8u, "logic_analyzer: readout.channels == 8");

        const nlohmann::json& ampmeterReadout = readoutByTypeId["meters.ampmeter"];
        TEST_ASSERT(ampmeterReadout.value("kind", std::string{}) == "scalar", "ampmeter: readout.kind == scalar");
        TEST_ASSERT(ampmeterReadout.value("unit", std::string{}) == "A", "ampmeter: readout.unit == A");

        const nlohmann::json& freqmeterReadout = readoutByTypeId["meters.freqmeter"];
        TEST_ASSERT(freqmeterReadout.value("unit", std::string{}) == "Hz", "freqmeter: readout.unit == Hz");

        const nlohmann::json& probeReadout = readoutByTypeId["meters.probe"];
        TEST_ASSERT(probeReadout.value("unit", std::string{}) == "V", "probe: readout.unit == V");

        TEST_ASSERT(interactionByTypeId.value("switches.push", std::string{}) == "momentary", "push: interaction == momentary");
        TEST_ASSERT(interactionByTypeId.value("switches.switch", std::string{}) == "toggle", "switch: interaction == toggle");
        TEST_ASSERT(interactionByTypeId.value("switches.switch_dip", std::string{}) == "toggle", "switch_dip: interaction == toggle");

#ifdef DEVICES_LIBRARY_JSON_PATH
        const std::filesystem::path libraryPath = DEVICES_LIBRARY_JSON_PATH;
        if (std::filesystem::exists(libraryPath)) {
            send("loadDeviceLibrary", {{"path", libraryPath.string()}});
            const nlohmann::json afterResp = send("getPropertySchemas", nlohmann::json::object());
            const nlohmann::json& afterSchemas = afterResp["payload"]["schemasByTypeId"];
            TEST_ASSERT(afterSchemas.contains("example.blinker"), "example.blinker (plugin) aparece depois de loadDeviceLibrary");
            TEST_ASSERT(afterSchemas.contains("passive.resistor"), "resistor (built-in) continua presente depois do loadDeviceLibrary");

            // Built-in agora também pode declarar tradução no Core -- pedir "en" resolve o grupo traduzido.
            const nlohmann::json enResp = send("getPropertySchemas", {{"language", "en"}});
            const nlohmann::json& enResistorSchema = enResp["payload"]["schemasByTypeId"]["passive.resistor"][0];
            TEST_ASSERT(enResistorSchema.value("group", std::string{}) == "Electrical", "resistor: language=en resolve group traduzido");
        } else {
            std::fprintf(stderr, "  [info] %s não existe -- pulando verificação pós-loadDeviceLibrary.\n", libraryPath.string().c_str());
        }
#endif

        send("shutdown", nlohmann::json::object());
        clientClose(conn);
    }

    serverThread.join();
    TEST_ASSERT(serverResult == 0, "servidor encerrou com codigo 0 apos shutdown");
}

// Teste 4f: setProperty via IPC valida tipo/faixa/nome com built-in e reflete errorCode estável.
// Também cobre readOnly e requiresRestart via plugins reais/fixture quando os artefatos existem.
static void testSetPropertyValidationOverIpc() {
    std::fprintf(stderr, "\n[T4f] 'setProperty' via IPC valida tipo/faixa/nome e retorna errorCode estavel\n");

    const std::string pipeName = "lasecsimul-bootstrap-test-setproperty";
    int serverResult = -1;
    std::thread serverThread([&] {
        lasecsimul::app::CoreApplication app({pipeName});
        serverResult = app.run();
    });

#ifdef _WIN32
    void* conn = clientConnect(pipeName);
    TEST_ASSERT(conn != INVALID_HANDLE_VALUE, "cliente conectou");
#else
    int conn = clientConnect(pipeName);
    TEST_ASSERT(conn >= 0, "cliente conectou");
#endif

    if (
#ifdef _WIN32
        conn != INVALID_HANDLE_VALUE
#else
        conn >= 0
#endif
    ) {
        int nextId = 1;
        auto send = [&](const std::string& type, const nlohmann::json& payload) -> nlohmann::json {
            const nlohmann::json req = {{"id", std::to_string(nextId++)},
                                        {"type", type},
                                        {"payload", payload},
                                        {"protocolVersion", lasecsimul::ipc::PROTOCOL_VERSION}};
            clientWriteLine(conn, req.dump());
            return nlohmann::json::parse(clientReadLine(conn));
        };
        auto payloadString = [](const nlohmann::json& response, const char* key) -> std::string {
            if (!response.contains("payload") || !response["payload"].is_object()) return {};
            return response["payload"].value(key, std::string{});
        };
        auto payloadBool = [](const nlohmann::json& response, const char* key) -> bool {
            if (!response.contains("payload") || !response["payload"].is_object()) return false;
            return response["payload"].value(key, false);
        };

        send("hello", {{"clientVersion", "0.1.0"}});

        const std::string resistor =
            send("addComponent", {{"typeId", "passive.resistor"},
                                   {"properties", {{"resistance", 1000.0}}}})["payload"]["instanceId"];

        const nlohmann::json validResp =
            send("setProperty", {{"instanceId", resistor}, {"name", "resistance"}, {"value", 2200.0}});
        TEST_ASSERT(validResp.value("ok", false), "setProperty aceita valor valido no resistor built-in");

        const nlohmann::json wrongTypeResp =
            send("setProperty", {{"instanceId", resistor}, {"name", "resistance"}, {"value", "abc"}});
        TEST_ASSERT(!wrongTypeResp.value("ok", true), "setProperty rejeita tipo invalido");
        TEST_ASSERT(payloadString(wrongTypeResp, "errorCode") == "type_mismatch",
                    "errorCode=type_mismatch para tipo invalido");

        const nlohmann::json outOfRangeResp =
            send("setProperty", {{"instanceId", resistor}, {"name", "resistance"}, {"value", -5.0}});
        TEST_ASSERT(!outOfRangeResp.value("ok", true), "setProperty rejeita valor fora da faixa");
        TEST_ASSERT(payloadString(outOfRangeResp, "errorCode") == "out_of_range",
                    "errorCode=out_of_range para valor fora da faixa");

        const nlohmann::json unknownPropertyResp =
            send("setProperty", {{"instanceId", resistor}, {"name", "doesNotExist"}, {"value", 1.0}});
        TEST_ASSERT(!unknownPropertyResp.value("ok", true), "setProperty rejeita propriedade desconhecida");
        TEST_ASSERT(payloadString(unknownPropertyResp, "errorCode") == "unknown_property",
                    "errorCode=unknown_property para nome inexistente");

#ifdef DEVICES_LIBRARY_JSON_PATH
        const std::filesystem::path restartFixture = createRequiresRestartLibraryFixture();
        if (!restartFixture.empty()) {
            const nlohmann::json loadRestartResp = send("loadDeviceLibrary", {{"path", restartFixture.string()}});
            TEST_ASSERT(loadRestartResp.value("ok", false), "loadDeviceLibrary da fixture requiresRestart funciona");

            const nlohmann::json blinkerResp =
                send("addComponent", {{"typeId", "example.blinker.requires_restart"},
                                       {"properties", {{"periodMs", 500.0}}},
                                       {"pins", {{{"id", "out"}}, {{"id", "vcc"}}, {{"id", "gnd"}}}}});
            TEST_ASSERT(blinkerResp.value("ok", false), "addComponent da fixture requiresRestart funciona");
            if (blinkerResp.value("ok", false)) {
                const std::string blinker = blinkerResp["payload"]["instanceId"];
                const nlohmann::json restartResp =
                    send("setProperty", {{"instanceId", blinker}, {"name", "periodMs"}, {"value", 250.0}});
                TEST_ASSERT(restartResp.value("ok", false), "setProperty aplica mudanca em propriedade requiresRestart");
                TEST_ASSERT(payloadBool(restartResp, "requiresRestart"),
                            "payload.requiresRestart=true quando o schema declara a flag");
            }
        } else {
            const std::filesystem::path libraryPath = DEVICES_LIBRARY_JSON_PATH;
            if (std::filesystem::exists(libraryPath)) {
                send("loadDeviceLibrary", {{"path", libraryPath.string()}});
            } else {
                std::fprintf(stderr, "  [info] devices/library.json nao existe -- pulando plugins ABI.\n");
            }
            std::fprintf(stderr,
                         "  [info] artefato real do example-blinker nao existe -- pulando requiresRestart.\n");
        }
#endif

        send("shutdown", nlohmann::json::object());
        clientClose(conn);
    }

    serverThread.join();
    TEST_ASSERT(serverResult == 0, "servidor encerrou com codigo 0 apos shutdown");
}

// Teste 4: Core encerra com shutdown
// Teste de caracterização (revisão arquitetural 2026-07-20, docs/33-plano-revisao-arquitetural-core.md
// seção 9.2): 6 verbos (loadMcuFirmware, drainUart, writeUart, getMcuLogs, stopMcuFirmware,
// getComponentStates) não tinham NENHUMA cobertura via JSON real sobre o pipe -- só chamadas C++
// diretas em SimulationSession em outros testes, o que prova que o MÉTODO funciona mas não que o
// parsing/marshalling/mapeamento de erro da mensagem JSON correspondente está correto. Cobre os
// caminhos de erro (sem precisar de um processo QEMU real) e o caminho de sucesso de
// getComponentStates (batelada), que já não precisa de MCU nenhuma.
static void testUartAndMcuVerbsOverIpc() {
    std::fprintf(stderr, "\n[T4h] loadMcuFirmware/drainUart/writeUart/getMcuLogs/stopMcuFirmware/getComponentStates via IPC\n");

    const std::string pipeName = "lasecsimul-bootstrap-test-uart-mcu-verbs";
    int serverResult = -1;
    std::thread serverThread([&] {
        lasecsimul::app::CoreApplication app({pipeName});
        serverResult = app.run();
    });

#ifdef _WIN32
    void* conn = clientConnect(pipeName);
    TEST_ASSERT(conn != INVALID_HANDLE_VALUE, "cliente conectou");
#else
    int conn = clientConnect(pipeName);
    TEST_ASSERT(conn >= 0, "cliente conectou");
#endif

    if (
#ifdef _WIN32
        conn != INVALID_HANDLE_VALUE
#else
        conn >= 0
#endif
    ) {
        int nextId = 1;
        auto send = [&](const std::string& type, const nlohmann::json& payload) -> nlohmann::json {
            const nlohmann::json req = {{"id", std::to_string(nextId++)},
                                         {"type", type},
                                         {"payload", payload},
                                         {"protocolVersion", lasecsimul::ipc::PROTOCOL_VERSION}};
            clientWriteLine(conn, req.dump());
            return nlohmann::json::parse(clientReadLine(conn));
        };

        send("hello", {{"clientVersion", "0.1.0"}});

        // Duas instâncias reais, não-MCU, pra exercitar tanto erro (não é MCU/QEMU) quanto o caminho
        // de sucesso de getComponentStates (batelada) -- capacitor de novo por já ter getState()
        // real e determinístico (0.0V recém-criado), mesma escolha de testGetComponentStateOverIpc.
        const std::string cap1 = send("addComponent", {{"typeId", "passive.capacitor"}, {"properties", {{"capacitance", 1e-6}}}})["payload"]["instanceId"];
        const std::string cap2 = send("addComponent", {{"typeId", "passive.capacitor"}, {"properties", {{"capacitance", 2e-6}}}})["payload"]["instanceId"];

        // loadMcuFirmware: caminho vazio rejeita antes de tocar em qualquer componente.
        const nlohmann::json emptyPath = send("loadMcuFirmware", {{"instanceId", cap1}, {"firmwarePath", ""}});
        TEST_ASSERT(!emptyPath.value("ok", true), "loadMcuFirmware com firmwarePath vazio falha, não trava o Core");

        // loadMcuFirmware: componente real mas não-MCU rejeita com mensagem específica.
        const nlohmann::json notMcuLoad = send("loadMcuFirmware", {{"instanceId", cap1}, {"firmwarePath", "C:/nao-existe/merged.bin"}});
        TEST_ASSERT(!notMcuLoad.value("ok", true), "loadMcuFirmware num componente não-MCU falha, não trava o Core");

        // stopMcuFirmware: mesma checagem, componente real mas não-MCU.
        const nlohmann::json notMcuStop = send("stopMcuFirmware", {{"instanceId", cap1}});
        TEST_ASSERT(!notMcuStop.value("ok", true), "stopMcuFirmware num componente não-MCU falha, não trava o Core");

        // stopMcuFirmware: instanceId totalmente fora do intervalo (nunca existiu).
        const nlohmann::json outOfRangeStop = send("stopMcuFirmware", {{"instanceId", "999999"}});
        TEST_ASSERT(!outOfRangeStop.value("ok", true), "stopMcuFirmware com instanceId fora do intervalo falha, não trava o Core");

        // getMcuLogs: componente real mas não-MCU rejeita, não devolve log vazio silenciosamente.
        const nlohmann::json notMcuLogs = send("getMcuLogs", {{"instanceId", cap1}});
        TEST_ASSERT(!notMcuLogs.value("ok", true), "getMcuLogs num componente não-MCU falha, não trava o Core");

        // writeUart: dataHex com comprimento ímpar é rejeitado antes de tocar em qualquer propriedade.
        const nlohmann::json oddHex = send("writeUart", {{"instanceId", cap1}, {"dataHex", "abc"}});
        TEST_ASSERT(!oddHex.value("ok", true), "writeUart com dataHex de comprimento ímpar falha, não trava o Core");

        // writeUart: hex válido, mas o componente (capacitor) não tem a propriedade uart_tx_hex.
        const nlohmann::json notUartWrite = send("writeUart", {{"instanceId", cap1}, {"dataHex", "48656c6c6f"}});
        TEST_ASSERT(!notUartWrite.value("ok", true), "writeUart num componente sem uart_tx_hex falha, não trava o Core");

        // drainUart: componente real sem UART -- não deve travar o Core independente do resultado.
        const nlohmann::json drainResp = send("drainUart", {{"instanceId", cap1}});
        TEST_ASSERT(drainResp.is_object(), "drainUart num componente sem UART devolve JSON válido, não trava o Core");

        // getComponentStates (batelada): dois componentes reais, uma chamada só -- confirma que o
        // parsing do array "items" e o mapeamento key->stateHex funcionam de ponta a ponta pelo IPC.
        const nlohmann::json batchOk = send("getComponentStates", {{"items", {
            {{"key", "a"}, {"instanceId", cap1}},
            {{"key", "b"}, {"instanceId", cap2}},
        }}});
        TEST_ASSERT(batchOk.value("ok", false), "getComponentStates com duas instâncias reais responde ok");
        const auto& states = batchOk["payload"]["states"];
        TEST_ASSERT(states.contains("a") && states.contains("b"), "getComponentStates devolve as duas chaves pedidas");
        TEST_ASSERT(states.value("a", std::string{}).size() == 16 && states.value("b", std::string{}).size() == 16,
                    "getComponentStates devolve 16 hex chars (8 bytes) por instância de capacitor");

        const nlohmann::json frameOk = send("getTelemetryFrame", {
            {"subscription", {
                {"items", {{{"key", "cap-a"}, {"instanceId", cap1}},
                           {{"key", "cap-b"}, {"instanceId", cap2}}}},
                {"probes", nlohmann::json::array()},
            }},
            {"sinceGeneration", 0},
        });
        TEST_ASSERT(frameOk.value("ok", false), "getTelemetryFrame agrega um tick visual em um request");
        const auto& framePayload = frameOk["payload"];
        TEST_ASSERT(framePayload.value("telemetryGeneration", uint64_t{0}) > 0,
                    "frame publica geração monotônica explícita");
        TEST_ASSERT(framePayload.contains("planGeneration") && framePayload.contains("timestampNs"),
                    "frame inclui geração do plano e timestamp");
        TEST_ASSERT(framePayload["groups"]["componentStates"].contains("cap-a") &&
                        framePayload["groups"]["componentStates"].contains("cap-b") &&
                        framePayload["groups"].contains("nodeVoltages") &&
                        framePayload["groups"].contains("runtime"),
                    "frame transporta estados, tensões e runtime em grupos batelados");

        // getComponentStates (batelada): uma instância inválida no meio derruba a chamada inteira --
        // comportamento atual documentado explicitamente (sem sucesso parcial por item), não uma
        // suposição -- ver docs/33-plano-revisao-arquitetural-core.md.
        const nlohmann::json batchFail = send("getComponentStates", {{"items", {
            {{"key", "a"}, {"instanceId", cap1}},
            {{"key", "bad"}, {"instanceId", "999999"}},
        }}});
        TEST_ASSERT(!batchFail.value("ok", true), "getComponentStates com uma instância inválida na batelada falha por inteiro (sem sucesso parcial)");

        send("removeComponent", {{"instanceId", cap1}});
        send("removeComponent", {{"instanceId", cap2}});
        send("shutdown", nlohmann::json::object());
        clientClose(conn);
    }

    serverThread.join();
    TEST_ASSERT(serverResult == 0, "servidor encerrou com codigo 0 apos shutdown");
}

// Cobertura ponta a ponta do contrato multi-MCU: biblioteca real -> componentes reais ->
// duas cargas QEMU pelo JSON/pipe do Core -> paradas independentes. Depende dos artefatos locais.
static void testMultipleMcuFirmwareOverIpc() {
    std::fprintf(stderr, "\n[T4i] duas cargas ESP32/QEMU simultaneas via IPC real\n");
#if defined(_WIN32) && defined(QEMU_REAL_BINARY_PATH) && defined(ESP32_ADAPTER_DLL_PATH) && defined(REAL_MCU_LIBRARY_JSON_PATH)
    if (!std::filesystem::exists(QEMU_REAL_BINARY_PATH) || !std::filesystem::exists(ESP32_ADAPTER_DLL_PATH) ||
        !std::filesystem::exists(REAL_MCU_LIBRARY_JSON_PATH)) {
        std::fprintf(stderr, "  PULADO: QEMU, adapter ESP32 ou library.json ausente.\n");
        return;
    }
    _putenv_s("LASECSIMUL_NETWORK_MODE", "disabled");
    const auto createFlash = [](const char* suffix) {
        const auto path = std::filesystem::temp_directory_path() /
            (std::string("lasecsimul-ipc-multi-") + suffix + "-" +
             std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".bin");
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        std::vector<char> erased(4 * 1024 * 1024, static_cast<char>(0xFF));
        out.write(erased.data(), static_cast<std::streamsize>(erased.size()));
        if (!out) throw std::runtime_error("falha criando flash de teste");
        return path;
    };
    const auto flashA = createFlash("a");
    const auto flashB = createFlash("b");
    const std::string pipeName = "lasecsimul-bootstrap-test-multi-mcu-ipc";
    int serverResult = -1;
    std::thread serverThread([&] {
        lasecsimul::app::CoreApplication app({pipeName});
        serverResult = app.run();
    });
    void* conn = clientConnect(pipeName);
    TEST_ASSERT(conn != INVALID_HANDLE_VALUE, "cliente conectou ao Core para teste multi-MCU");
    if (conn != INVALID_HANDLE_VALUE) {
        int nextId = 1;
        auto send = [&](const std::string& type, const nlohmann::json& payload) {
            const nlohmann::json req = {{"id", std::to_string(nextId++)}, {"type", type}, {"payload", payload},
                                        {"protocolVersion", lasecsimul::ipc::PROTOCOL_VERSION}};
            clientWriteLine(conn, req.dump());
            return nlohmann::json::parse(clientReadLine(conn));
        };
        send("hello", {{"clientVersion", "0.1.0"}});
        const auto library = send("loadDeviceLibrary", {{"path", REAL_MCU_LIBRARY_JSON_PATH}});
        TEST_ASSERT(library.value("ok", false), "Core registra a biblioteca MCU de producao pelo IPC");
        const auto addA = send("addComponent", {{"typeId", "espressif.esp32"}, {"properties", nlohmann::json::object()}});
        const auto addB = send("addComponent", {{"typeId", "espressif.esp32"}, {"properties", nlohmann::json::object()}});
        const std::string idA = addA.value("payload", nlohmann::json::object()).value("instanceId", std::string{});
        const std::string idB = addB.value("payload", nlohmann::json::object()).value("instanceId", std::string{});
        TEST_ASSERT(addA.value("ok", false) && addB.value("ok", false) && !idA.empty() && idA != idB,
                    "duas instancias ESP32 distintas foram criadas via IPC");
        const auto start = send("start", nlohmann::json::object());
        TEST_ASSERT(start.value("ok", false), "Core inicia a sessao antes das cargas QEMU");
        const char* configuredQemu = std::getenv("LASECSIMUL_TEST_QEMU_BINARY");
        const std::string qemuBinary = configuredQemu && *configuredQemu
                                           ? configuredQemu
                                           : QEMU_REAL_BINARY_PATH;
        const auto loadA = send("loadMcuFirmware", {{"instanceId", idA}, {"firmwarePath", flashA.string()},
                                                    {"qemuBinaryOverride", qemuBinary}, {"startPaused", false}});
        const auto loadB = send("loadMcuFirmware", {{"instanceId", idB}, {"firmwarePath", flashB.string()},
                                                    {"qemuBinaryOverride", qemuBinary}, {"startPaused", false}});
        TEST_ASSERT(loadA.value("ok", false) && loadB.value("ok", false),
                    "duas cargas QEMU reais aceitas sequencialmente pelo dispatch IPC");
        const auto logsA = send("getMcuLogs", {{"instanceId", idA}});
        const auto logsB = send("getMcuLogs", {{"instanceId", idB}});
        const std::string textA = logsA.value("payload", nlohmann::json::object()).value("logs", std::string{});
        const std::string textB = logsB.value("payload", nlohmann::json::object()).value("logs", std::string{});
        const auto mapped = [](const std::string& logs) {
            return logs.find("arena mapped") != std::string::npos ||
                   logs.find("vNext-B mapping/events attached") != std::string::npos;
        };
        TEST_ASSERT(logsA.value("ok", false) && logsB.value("ok", false) && mapped(textA) && mapped(textB),
                    "logs IPC confirm que os dois QEMUs mapearam arenas distintas e iniciaram juntos");
        const auto stopA = send("stopMcuFirmware", {{"instanceId", idA}});
        const auto logsBAfterStopA = send("getMcuLogs", {{"instanceId", idB}});
        const auto stopB = send("stopMcuFirmware", {{"instanceId", idB}});
        TEST_ASSERT(stopA.value("ok", false) && logsBAfterStopA.value("ok", false) && stopB.value("ok", false),
                    "parar a instancia A preserva acesso a B, e ambas podem ser paradas separadamente via IPC");
        send("stop", nlohmann::json::object());
        send("shutdown", nlohmann::json::object());
        clientClose(conn);
    }
    serverThread.join();
    std::error_code ec;
    std::filesystem::remove(flashA, ec);
    std::filesystem::remove(flashB, ec);
    TEST_ASSERT(serverResult == 0, "Core encerrou apos teste multi-MCU IPC");
#else
    std::fprintf(stderr, "  PULADO: teste de processos QEMU via IPC habilitado para Windows.\n");
#endif
}

static void testCoreShutdown() {
    std::fprintf(stderr, "\n[T4] Core encerra com mensagem 'shutdown'\n");

    const std::string pipeName = "lasecsimul-bootstrap-test-shutdown";
    int serverResult = -1;
    std::thread serverThread([&] {
        lasecsimul::app::CoreApplication app({pipeName});
        serverResult = app.run();
    });

#ifdef _WIN32
    void* conn = clientConnect(pipeName);
    TEST_ASSERT(conn != INVALID_HANDLE_VALUE, "cliente conectou");
#else
    int conn = clientConnect(pipeName);
    TEST_ASSERT(conn >= 0, "cliente conectou");
#endif

    if (
#ifdef _WIN32
        conn != INVALID_HANDLE_VALUE
#else
        conn >= 0
#endif
    ) {
        // Handshake
        const nlohmann::json hello = {
            {"id", "1"}, {"type", "hello"},
            {"payload", {{"clientVersion", "0.1.0"}}},
            {"protocolVersion", lasecsimul::ipc::PROTOCOL_VERSION}
        };
        clientWriteLine(conn, hello.dump());
        clientReadLine(conn);

        // Shutdown
        const nlohmann::json shutdown = {
            {"id", "2"}, {"type", "shutdown"},
            {"payload", nlohmann::json::object()},
            {"protocolVersion", lasecsimul::ipc::PROTOCOL_VERSION}
        };
        clientWriteLine(conn, shutdown.dump());
        const std::string rawResp = clientReadLine(conn);
        try {
            auto resp = nlohmann::json::parse(rawResp);
            TEST_ASSERT(resp.value("ok", false), "resposta shutdown ok == true");
        } catch (...) {
            TEST_ASSERT(false, "resposta shutdown é JSON válido");
        }
        clientClose(conn);
    }

    serverThread.join();
    TEST_ASSERT(serverResult == 0, "shutdown encerrou servidor com código 0");
}

// Integração temporal real: condição registrada pelo protocolo, avaliada pelo
// worker do Scheduler e devolvida como notificação assíncrona no mesmo pipe.
static void testPauseConditionNotificationOverIpc() {
    std::fprintf(stderr, "\n[T4g] condicao de pausa dispara notificacao IPC no passo do Core\n");
    const std::string pipeName = "lasecsimul-bootstrap-test-pause-condition";
    int serverResult = -1;
    std::thread serverThread([&] {
        lasecsimul::app::CoreApplication app({pipeName});
        serverResult = app.run();
    });
#ifdef _WIN32
    void* conn = clientConnect(pipeName);
    const bool connected = conn != INVALID_HANDLE_VALUE;
#else
    int conn = clientConnect(pipeName);
    const bool connected = conn >= 0;
#endif
    TEST_ASSERT(connected, "cliente conectou para teste de pausa");
    if (connected) {
        int nextId = 1;
        std::vector<nlohmann::json> notifications;
        auto send = [&](const std::string& type, const nlohmann::json& payload) {
            const std::string id = std::to_string(nextId++);
            clientWriteLine(conn, nlohmann::json{{"id",id},{"type",type},{"payload",payload},
                {"protocolVersion",lasecsimul::ipc::PROTOCOL_VERSION}}.dump());
            for (;;) {
                const nlohmann::json message = nlohmann::json::parse(clientReadLine(conn));
                if (message.contains("id") && message.value("id", std::string{}) == id) return message;
                notifications.push_back(message);
            }
        };
        send("hello", {{"clientVersion","0.1.0"}});
        send("addComponent", {{"typeId","sources.clock"},{"instanceName","CLK"},
            {"properties",{{"freqHz",1000.0},{"voltage",5.0},{"alwaysOn",true}}}});
        const nlohmann::json condition = send("setPauseCondition", {{"ownerId","analyzer"},{"expression","rising(CLK.out)"}});
        if (!condition.value("ok", false)) std::fprintf(stderr, "  [info] rejeicao: %s\n", condition.dump().c_str());
        TEST_ASSERT(condition.value("ok", false), "Core aceita e compila a condicao pelo IPC");
        send("start", nlohmann::json::object());

        // O start pode responder antes da notificacao. Uma requisicao sincronizadora
        // posterior permite consumir qualquer notificacao que tenha sido enfileirada.
        for (int attempt = 0; attempt < 20 && notifications.empty(); ++attempt) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            send("getSimulationTime", nlohmann::json::object());
        }
        const auto triggered = std::find_if(notifications.begin(), notifications.end(), [](const nlohmann::json& n) {
            return n.value("type", std::string{}) == "pauseConditionTriggered";
        });
        TEST_ASSERT(triggered != notifications.end(), "Core envia pauseConditionTriggered sem polling da UI");
        if (triggered != notifications.end()) {
            TEST_ASSERT((*triggered)["payload"].value("ownerId", std::string{}) == "analyzer", "evento preserva ownerId");
            TEST_ASSERT((*triggered)["payload"].value("simulationTimeNs", uint64_t{0}) > 0, "evento informa instante simulado exato");
        }
        send("shutdown", nlohmann::json::object());
        clientClose(conn);
    }
    serverThread.join();
    TEST_ASSERT(serverResult == 0, "servidor encerrou apos teste de pausa");
}

// [FIX] getProperty IPC head-of-line blocking (2026-08-28) -- getProperty() must never wait on
// Scheduler::m_mutex from the strictly single-threaded IPC dispatch thread (IpcServer::processLoop):
// a contended wait there blocks every other queued request, including trivial ones like
// getSimulationTime, behind it. Fixed by routing getProperty through
// SimulationSession::tryPropertyValueOf() (trySynchronized()) instead of the blocking
// propertyValueOf(); on contention it now returns a distinct BUSY response immediately rather
// than waiting. propertyValueOf() itself, and its other callers (writeUart/getUartStatus), are
// unchanged -- known residual head-of-line risk there, out of scope for this fix.
//
// Teste 4h: contrato de resposta de 'getProperty' distingue SUCCESS / unknown_property / busy.
static void testGetPropertyContractOverIpc() {
    std::fprintf(stderr, "\n[T4h] 'getProperty' distingue SUCCESS / unknown_property / busy\n");

    const std::string pipeName = "lasecsimul-bootstrap-test-getproperty-contract";
    lasecsimul::app::CoreApplication app({pipeName});
    int serverResult = -1;
    std::thread serverThread([&] { serverResult = app.run(); });

#ifdef _WIN32
    void* conn = clientConnect(pipeName);
    const bool connected = conn != INVALID_HANDLE_VALUE;
#else
    int conn = clientConnect(pipeName);
    const bool connected = conn >= 0;
#endif
    TEST_ASSERT(connected, "cliente conectou");

    if (connected) {
        int nextId = 1;
        auto send = [&](const std::string& type, const nlohmann::json& payload) -> nlohmann::json {
            const nlohmann::json req = {{"id", std::to_string(nextId++)},
                                         {"type", type},
                                         {"payload", payload},
                                         {"protocolVersion", lasecsimul::ipc::PROTOCOL_VERSION}};
            clientWriteLine(conn, req.dump());
            return nlohmann::json::parse(clientReadLine(conn));
        };

        send("hello", {{"clientVersion", "0.1.0"}});

        const std::string resistor = send("addComponent", {{"typeId", "passive.resistor"},
                                                             {"properties", {{"resistance", 1000.0}}}})["payload"]["instanceId"];

        // SUCCESS
        const nlohmann::json successResp = send("getProperty", {{"instanceId", resistor}, {"name", "resistance"}});
        TEST_ASSERT(successResp.value("ok", false), "getProperty de propriedade existente responde ok=true");
        TEST_ASSERT(successResp["payload"].value("value", -1.0) == 1000.0, "getProperty devolve o valor correto");
        TEST_ASSERT(!successResp["payload"].contains("errorCode"), "resposta de sucesso nao contem errorCode");

        // UNKNOWN_PROPERTY
        const nlohmann::json unknownResp = send("getProperty", {{"instanceId", resistor}, {"name", "propriedade_que_nao_existe"}});
        TEST_ASSERT(!unknownResp.value("ok", true), "getProperty de propriedade inexistente responde ok=false");
        TEST_ASSERT(unknownResp["payload"].value("errorCode", std::string{}) == "unknown_property",
                    "errorCode == unknown_property para propriedade inexistente");

        // BUSY -- segura Scheduler::m_mutex numa thread separada, então tenta ler durante a espera.
        std::atomic<bool> lockAcquired{false};
        std::atomic<bool> releaseRequested{false};
        std::thread lockHolder([&] {
            app.sessionForTesting().scheduler().synchronized([&] {
                lockAcquired.store(true, std::memory_order_release);
                while (!releaseRequested.load(std::memory_order_acquire)) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
            });
        });
        for (int attempt = 0; attempt < 500 && !lockAcquired.load(std::memory_order_acquire); ++attempt) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        TEST_ASSERT(lockAcquired.load(std::memory_order_acquire), "thread auxiliar conseguiu tomar Scheduler::m_mutex");

        const nlohmann::json busyResp = send("getProperty", {{"instanceId", resistor}, {"name", "resistance"}});
        releaseRequested.store(true, std::memory_order_release);
        lockHolder.join();

        TEST_ASSERT(!busyResp.value("ok", true), "getProperty com Scheduler::m_mutex ocupado responde ok=false");
        TEST_ASSERT(busyResp["payload"].value("errorCode", std::string{}) == "busy",
                    "errorCode == busy quando o Scheduler esta ocupado -- distinto de unknown_property");

        send("shutdown", nlohmann::json::object());
        clientClose(conn);
    }

    serverThread.join();
    TEST_ASSERT(serverResult == 0, "servidor encerrou com codigo 0 apos shutdown");
}

// Teste 4i (DECISIVO): sob contencao artificial e sustentada de Scheduler::m_mutex, prova que o
// dispatch serial de IPC nao fica mais bloqueado atras de um getProperty -- getSimulationTime e
// stop, enviados logo em seguida, respondem prontamente. Bound generoso (bem abaixo do timeout de
// 30s do cliente real, tolerante a scheduling do Windows/CI) -- prova "prompt/nonblocking", nao
// microbenchmark de latencia de IPC.
static void testGetPropertyHeadOfLineRemovedOverIpc() {
    std::fprintf(stderr, "\n[T4i] contencao de Scheduler::m_mutex nao bloqueia mais o dispatch serial de IPC\n");

    const std::string pipeName = "lasecsimul-bootstrap-test-getproperty-hol";
    lasecsimul::app::CoreApplication app({pipeName});
    int serverResult = -1;
    std::thread serverThread([&] { serverResult = app.run(); });

#ifdef _WIN32
    void* conn = clientConnect(pipeName);
    const bool connected = conn != INVALID_HANDLE_VALUE;
#else
    int conn = clientConnect(pipeName);
    const bool connected = conn >= 0;
#endif
    TEST_ASSERT(connected, "cliente conectou");

    if (connected) {
        int nextId = 1;
        auto send = [&](const std::string& type, const nlohmann::json& payload) -> nlohmann::json {
            const nlohmann::json req = {{"id", std::to_string(nextId++)},
                                         {"type", type},
                                         {"payload", payload},
                                         {"protocolVersion", lasecsimul::ipc::PROTOCOL_VERSION}};
            clientWriteLine(conn, req.dump());
            return nlohmann::json::parse(clientReadLine(conn));
        };

        send("hello", {{"clientVersion", "0.1.0"}});
        const std::string resistor = send("addComponent", {{"typeId", "passive.resistor"},
                                                             {"properties", {{"resistance", 1000.0}}}})["payload"]["instanceId"];
        send("start", nlohmann::json::object());

        // Segura Scheduler::m_mutex por um periodo bem mais longo do que o bound "prompt" abaixo
        // exige -- se getProperty/getSimulationTime/stop respondessem esperando o mutex liberar,
        // eles estourariam esse bound com folga enquanto o hold ainda estivesse ativo.
        constexpr auto kHoldDuration = std::chrono::milliseconds(4000);
        constexpr auto kPromptBound = std::chrono::milliseconds(2000); // generoso, nao microbenchmark
        std::atomic<bool> lockAcquired{false};
        std::thread lockHolder([&] {
            app.sessionForTesting().scheduler().synchronized([&] {
                lockAcquired.store(true, std::memory_order_release);
                std::this_thread::sleep_for(kHoldDuration);
            });
        });
        for (int attempt = 0; attempt < 500 && !lockAcquired.load(std::memory_order_acquire); ++attempt) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        TEST_ASSERT(lockAcquired.load(std::memory_order_acquire), "thread auxiliar conseguiu tomar Scheduler::m_mutex");

        const auto t0 = std::chrono::steady_clock::now();
        const nlohmann::json busyResp = send("getProperty", {{"instanceId", resistor}, {"name", "resistance"}});
        const auto t1 = std::chrono::steady_clock::now();
        const nlohmann::json timeResp = send("getSimulationTime", nlohmann::json::object());
        const auto t2 = std::chrono::steady_clock::now();
        const nlohmann::json stopResp = send("stop", nlohmann::json::object());
        const auto t3 = std::chrono::steady_clock::now();

        lockHolder.join();

        TEST_ASSERT(!busyResp.value("ok", true) && busyResp["payload"].value("errorCode", std::string{}) == "busy",
                    "getProperty responde BUSY (nao trava) com o mutex ocupado");
        TEST_ASSERT((t1 - t0) < kPromptBound, "getProperty (BUSY) responde dentro do bound generoso");

        // Esta e' a prova decisiva do fix: getSimulationTime, enviado imediatamente apos o
        // getProperty ocupado, na MESMA conexao serial, responde pronto -- ele NAO ficou
        // enfileirado atras do getProperty (que teria, antes do fix, bloqueado a thread de
        // dispatch inteira em Scheduler::synchronized() ate o hold liberar).
        TEST_ASSERT(timeResp.value("ok", false), "getSimulationTime enviado logo apos o BUSY responde ok=true");
        TEST_ASSERT((t2 - t1) < kPromptBound,
                    "getSimulationTime responde prontamente -- NAO fica preso atras do getProperty ocupado");

        // 'stop' e' DIFERENTE por natureza: seu handler (SimulationSession::stopSimulation() ->
        // Scheduler::stop()) precisa genuinamente sincronizar com quem quer que esteja segurando
        // Scheduler::m_mutex para parar a simulacao com seguranca -- isso NAO faz parte do bug de
        // head-of-line blocking que este fix corrige (que era: uma leitura pura/read-only,
        // getProperty, bloqueando a fila de dispatch por uma razao evitavel). O que importa aqui
        // e' que o PEDIDO 'stop' foi lido e despachado prontamente (nao ficou preso atras do
        // getProperty na fila -- ja provado acima pelo getSimulationTime ter respondido antes dele
        // sequer ser enviado); quanto tempo o PROPRIO handler de 'stop' leva para sincronizar com
        // o mutex ocupado e' uma caracteristica esperada e separada, nao um bound "prompt".
        TEST_ASSERT(stopResp.value("ok", false), "stop enviado logo apos responde ok=true (eventualmente)");
        TEST_ASSERT((t3 - t2) < (kHoldDuration + kPromptBound),
                    "stop completa em tempo compativel com sincronizar com o hold do mutex -- sem atraso "
                    "adicional inexplicado (nao e' um bound 'prompt': stop() genuinamente espera o mutex)");

        std::fprintf(stderr, "  [info] getProperty(BUSY)=%lldms getSimulationTime=%lldms stop=%lldms hold=%lldms\n",
                     static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count()),
                     static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(t2 - t1).count()),
                     static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(t3 - t2).count()),
                     static_cast<long long>(kHoldDuration.count()));

        send("shutdown", nlohmann::json::object());
        clientClose(conn);
    }

    serverThread.join();
    TEST_ASSERT(serverResult == 0, "servidor encerrou com codigo 0 apos shutdown");
}

// [FIX] writeUart/getUartStatus serial-IPC head-of-line blocking (2026-08-28).
//
// writeUart's own side effect (setProperty("uart_tx_hex", ...)) is applied BEFORE the two
// trailing pending/dropped telemetry reads that were converted to tryPropertyValueOf() -- see
// CoreApplication.cpp's writeUart handler: the write call and its `if (const auto error = ...)
// throw` are the only things that can make the response ok=false, and both execute strictly
// before either trailing read. This is a static, source-order fact, not something a live test
// needs to (re)establish -- it is documented here, at the point that motivated it, rather than
// re-derived through a live-contention writeUart test.
//
// A live test analogous to testGetPropertyHeadOfLineRemovedOverIpc() was deliberately NOT built
// for writeUart specifically: writeUart's write goes through
// SimulationSession::setProperty()->runViaCommandQueue()->future.get(), which blocks the IPC
// thread until the SCHEDULER THREAD ITSELF drains the command queue (Scheduler.cpp's
// drainCommandQueue() call sites are only reached from inside the Scheduler thread's own
// Scheduler::m_mutex-locked sections). An externally-held Scheduler::m_mutex (the same technique
// used below and in the getProperty test) would therefore also starve the Scheduler thread's own
// progress, stalling setProperty()'s future.get() itself -- BEFORE either trailing read is even
// reached -- rather than isolating contention to specifically the trailing telemetry reads this
// fix targets. There is no simple/deterministic way to build that narrower window with existing
// test infrastructure; building one would require a new, single-purpose synchronization hook,
// which was judged not justified given the static proof above plus normal regression coverage
// (testUartAndMcuVerbsOverIpc, unchanged, still exercises writeUart's/getUartStatus's failure
// paths) already establish correctness for what this change actually touches.
//
// getUartStatus has NO such complication (pure read, no setProperty/command-queue call at all),
// so its own decisive HOL test below uses the same external-hold technique with no caveat.

// Teste 4j (DECISIVO para getUartStatus): mesma tecnica de testGetPropertyHeadOfLineRemovedOverIpc
// -- getUartStatus deve responder BUSY prontamente sob contencao sustentada de Scheduler::m_mutex,
// e um getSimulationTime enviado logo em seguida, na mesma conexao serial, deve responder pronto
// tambem -- provando que getUartStatus nao bloqueia mais o dispatch serial de IPC atras de si.
static void testGetUartStatusHeadOfLineRemovedOverIpc() {
    std::fprintf(stderr, "\n[T4j] contencao de Scheduler::m_mutex nao bloqueia mais getUartStatus\n");

    const std::string pipeName = "lasecsimul-bootstrap-test-getuartstatus-hol";
    lasecsimul::app::CoreApplication app({pipeName});
    int serverResult = -1;
    std::thread serverThread([&] { serverResult = app.run(); });

#ifdef _WIN32
    void* conn = clientConnect(pipeName);
    const bool connected = conn != INVALID_HANDLE_VALUE;
#else
    int conn = clientConnect(pipeName);
    const bool connected = conn >= 0;
#endif
    TEST_ASSERT(connected, "cliente conectou");

    if (connected) {
        int nextId = 1;
        auto send = [&](const std::string& type, const nlohmann::json& payload) -> nlohmann::json {
            const nlohmann::json req = {{"id", std::to_string(nextId++)},
                                         {"type", type},
                                         {"payload", payload},
                                         {"protocolVersion", lasecsimul::ipc::PROTOCOL_VERSION}};
            clientWriteLine(conn, req.dump());
            return nlohmann::json::parse(clientReadLine(conn));
        };

        send("hello", {{"clientVersion", "0.1.0"}});
        // A propriedade nao precisa existir de verdade: o caminho BUSY sai antes de qualquer
        // checagem de propriedade/componente (tryPropertyValueOf's outer nullopt e' decidido pela
        // aquisicao do mutex, nao pelo lookup) -- um capacitor comum basta, mesma escolha de
        // simplicidade ja usada pelos outros testes deste arquivo.
        const std::string cap = send("addComponent", {{"typeId", "passive.capacitor"},
                                                        {"properties", {{"capacitance", 1e-6}}}})["payload"]["instanceId"];
        send("start", nlohmann::json::object());

        constexpr auto kHoldDuration = std::chrono::milliseconds(4000);
        constexpr auto kPromptBound = std::chrono::milliseconds(2000); // generoso, nao microbenchmark
        std::atomic<bool> lockAcquired{false};
        std::thread lockHolder([&] {
            app.sessionForTesting().scheduler().synchronized([&] {
                lockAcquired.store(true, std::memory_order_release);
                std::this_thread::sleep_for(kHoldDuration);
            });
        });
        for (int attempt = 0; attempt < 500 && !lockAcquired.load(std::memory_order_acquire); ++attempt) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        TEST_ASSERT(lockAcquired.load(std::memory_order_acquire), "thread auxiliar conseguiu tomar Scheduler::m_mutex");

        const auto t0 = std::chrono::steady_clock::now();
        const nlohmann::json busyResp = send("getUartStatus", {{"instanceId", cap}});
        const auto t1 = std::chrono::steady_clock::now();
        const nlohmann::json timeResp = send("getSimulationTime", nlohmann::json::object());
        const auto t2 = std::chrono::steady_clock::now();

        lockHolder.join();

        TEST_ASSERT(!busyResp.value("ok", true) && busyResp["payload"].value("errorCode", std::string{}) == "busy",
                    "getUartStatus responde BUSY (nao trava) com o mutex ocupado");
        TEST_ASSERT(!busyResp["payload"].contains("pending"),
                    "resposta BUSY nao inclui pending=0 fabricado -- ausente, nao substituido");
        TEST_ASSERT((t1 - t0) < kPromptBound, "getUartStatus (BUSY) responde dentro do bound generoso");

        TEST_ASSERT(timeResp.value("ok", false), "getSimulationTime enviado logo apos o BUSY responde ok=true");
        TEST_ASSERT((t2 - t1) < kPromptBound,
                    "getSimulationTime responde prontamente -- NAO fica preso atras do getUartStatus ocupado");

        std::fprintf(stderr, "  [info] getUartStatus(BUSY)=%lldms getSimulationTime=%lldms hold=%lldms\n",
                     static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count()),
                     static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(t2 - t1).count()),
                     static_cast<long long>(kHoldDuration.count()));

        send("shutdown", nlohmann::json::object());
        clientClose(conn);
    }

    serverThread.join();
    TEST_ASSERT(serverResult == 0, "servidor encerrou com codigo 0 apos shutdown");
}

// ── main ───────────────────────────────────────────────────────────────────────

static void testLosslessSeriesOverIpc() {
    std::fprintf(stderr,"\n[Series flow] IPC real, consumidor lento e journal cheio\n");
    const std::string pipeName="lasecsimul-bootstrap-lossless-series";
    lasecsimul::app::CoreApplication app({pipeName});
    int serverResult=-1;
    std::thread serverThread([&]{serverResult=app.run();});
    auto conn=clientConnect(pipeName);
#ifdef _WIN32
    const bool connected=conn!=INVALID_HANDLE_VALUE;
#else
    const bool connected=conn>=0;
#endif
    TEST_ASSERT(connected,"cliente de séries conectou ao IPC real");
    if(connected) {
        unsigned nextId=0;
        auto send=[&](const std::string& type,const nlohmann::json& payload) {
            const auto id=std::to_string(++nextId);
            clientWriteLine(conn,nlohmann::json{{"id",id},{"type",type},{"payload",payload},
                {"protocolVersion",lasecsimul::ipc::PROTOCOL_VERSION}}.dump());
            for(;;) {
                auto response=nlohmann::json::parse(clientReadLine(conn));
                if(response.value("id",std::string{})==id) return response;
            }
        };
        send("hello",{{"clientVersion","0.1.0"}});
        const auto source=send("addComponent",{{"typeId","control.constant"},{"properties",{{"value",7.0}}}})
            .at("payload").at("instanceId").get<std::string>();
        const auto subscription=send("subscribeSeries",{{"channels",{{{"instanceId",source},{"port","out"}}}},
            {"periodNs",1000},{"capacityRows",8},{"lossless",true}});
        TEST_ASSERT(subscription.value("ok",false),"IPC aceita assinatura com retenção sem perda");
        const auto id=subscription.at("payload").at("subscriptionId").get<uint32_t>();
        auto& scheduler=app.sessionForTesting().scheduler();
        scheduler.configureAdaptiveTimeStep(1000,1,false);scheduler.setMaximumTimeStepNs(1000);
        scheduler.setRealTimeRate(0);
        TEST_ASSERT(send("start",nlohmann::json::object()).value("ok",false),"start responde pelo IPC");
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
        while(!scheduler.flowControlWaiting() && std::chrono::steady_clock::now()<deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        TEST_ASSERT(scheduler.flowControlWaiting(),"consumidor IPC lento segura o Core");
        const auto held=scheduler.nowNs();
        auto read=[&](uint64_t generation,uint64_t rows,uint64_t events) {
            const nlohmann::json request={{"subscription",{{"items",nlohmann::json::array()},
                {"probes",nlohmann::json::array()},{"series",{{{"subscriptionId",id},
                    {"generation",generation},{"sinceSeq",rows},{"sinceEventSeq",events},{"columns",1}}}}}}};
            auto response=send("getTelemetryFrame",request);
            // The running telemetry API returns the preceding requested snapshot.
            // Its first request may queue capture before any snapshot exists.
            const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(2);
            while(!response.value("ok",false) &&
                  response.value("error",std::string{}).find("telemetria ainda nao publicada")!=std::string::npos &&
                  std::chrono::steady_clock::now()<until) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                response=send("getTelemetryFrame",request);
            }
            if(!response.value("ok",false)) std::fprintf(stderr,"frame: %s\n",response.dump().c_str());
            TEST_ASSERT(response.value("ok",false),"getTelemetryFrame responde durante retenção");
            return response.at("payload").at("groups").at("series").at(0);
        };
        const auto first=read(0,0,0);
        TEST_ASSERT(first.at("lost")==0 && first.at("fromSeq")==0 && first.at("toSeq")==5,
                    "cinco linhas contíguas via pipe antes da retenção");
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
        TEST_ASSERT(scheduler.nowNs()==held,"ler pelo IPC não libera a retenção");
        auto ack=[&](uint64_t generation,uint64_t rows,uint64_t events) {
            auto response=send("acknowledgeSeries",{{"subscriptionId",id},{"generation",generation},
                {"toSeq",rows},{"nextEventSeq",events}});
            return response.value("ok",false) && response.at("payload").value("acknowledged",false);
        };
        const auto generation=first.at("generation").get<uint64_t>();
        TEST_ASSERT(!ack(generation+1,5,1) && !ack(generation,6,1),"IPC rejeita geração e cursor inválidos");
        TEST_ASSERT(send("pause",nlohmann::json::object()).value("ok",false),"pausa responde com fluxo retido");
        TEST_ASSERT(ack(generation,5,1),"IPC confirma somente o lote entregue");
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        TEST_ASSERT(scheduler.isPaused() && scheduler.nowNs()==held,"confirmação via IPC preserva pausa e tempo");
        for(unsigned i=0;i<lasecsimul::simulation::SignalRecorder::kEventCapacity;++i) {
            const auto changed=send("setProperty",{{"instanceId",source},{"name","value"},{"value",7.0}});
            TEST_ASSERT(changed.value("ok",false),"journal aceita propriedade enquanto há capacidade");
        }
        TEST_ASSERT(!send("setProperty",{{"instanceId",source},{"name","value"},{"value",99.0}}).value("ok",true),
                    "journal cheio rejeita propriedade pelo IPC antes de aplicá-la");
        const auto property=send("getProperty",{{"instanceId",source},{"name","value"}});
        TEST_ASSERT(property.at("payload").at("value")==7.0,"valor permanece intacto após rejeição");
        const auto journal=read(generation,5,1);
        TEST_ASSERT(journal.at("events").size()==lasecsimul::simulation::SignalRecorder::kEventCapacity,
                    "IPC entrega todos os eventos retidos sem sobrescrita");
        TEST_ASSERT(ack(generation,journal.at("toSeq"),journal.at("nextEventSeq")),"confirmar journal libera propriedades");
        TEST_ASSERT(send("setProperty",{{"instanceId",source},{"name","value"},{"value",8.0}}).value("ok",false),
                    "fila de comandos continua funcional depois de confirmar");
        TEST_ASSERT(send("unsubscribeSeries",{{"subscriptionId",id}}).at("payload").value("removed",false),
                    "IPC fecha consumidor e libera a retenção");
        send("stop",nlohmann::json::object());send("shutdown",nlohmann::json::object());clientClose(conn);
    }
    serverThread.join();TEST_ASSERT(serverResult==0,"Core encerra limpo após série sem perda");
}

int main(int argc,char** argv) {
    if(argc>=3 && std::strcmp(argv[1],"--serve-core")==0) {
        // Real Core IPC for cross-language integration tests; production executable is untouched.
        char pipeOption[]="--pipe";
        std::vector<char*> arguments{argv[0],pipeOption,argv[2]};
        for(int i=3;i<argc;++i) arguments.push_back(argv[i]);
        lasecsimul::app::CoreApplication app(lasecsimul::app::parseArgs(static_cast<int>(arguments.size()),arguments.data()));
        return app.run();
    }
    if(argc==2 && std::strcmp(argv[1],"--lossless-series")==0) {
        testLosslessSeriesOverIpc();
        return failures==0?0:1;
    }
    std::fprintf(stderr, "=== CoreBootstrapTest ===\n");
    testSessionCreatesEmpty();
    testCoreApplicationConstructs();
    testCoreAcceptsHello();
    testGetComponentStateOverIpc();
    testGetNodeVoltageOverIpc();
    testGetComponentCurrentOverIpc();
    testRegisterAdhocSubcircuitOverIpc();
    testRegisterAdhocSubcircuitWithInternalSubsystemsOverIpc();
    testSimulideComplexAbiEventsOverIpc();
    testGetPropertySchemasOverIpc();
    testSetPropertyValidationOverIpc();
    testUartAndMcuVerbsOverIpc();
    testMultipleMcuFirmwareOverIpc();
    testPauseConditionNotificationOverIpc();
    testGetPropertyContractOverIpc();
    testGetPropertyHeadOfLineRemovedOverIpc();
    testGetUartStatusHeadOfLineRemovedOverIpc();
    testCoreShutdown();

    if (failures == 0) {
        std::fprintf(stderr, "\nTodos os testes passaram.\n");
        return 0;
    }
    std::fprintf(stderr, "\n%d teste(s) FALHARAM.\n", failures);
    return 1;
}
