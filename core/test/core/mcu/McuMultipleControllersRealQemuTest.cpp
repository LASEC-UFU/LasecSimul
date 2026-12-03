// Lacuna real de cobertura encontrada na revisão arquitetural de 2026-07-20
// (docs/33-plano-revisao-arquitetural-core.md, seção 9.2): nenhum teste da suíte inteira sobe 2+
// McuController/processos QEMU reais simultaneamente -- McuControllerRealQemuTest usa exatamente UMA
// instância, QemuProcessManagerTest usa processos fake sequenciais. Sem isso não há como caracterizar
// (linha de base) nem depois validar (regressão) colisão de nome de arena, isolamento de rede por
// instância, nem overhead agregado com múltiplas MCUs -- pré-requisito explícito antes de
// PERF-12 (thread dedicada por MCU) nesta mesma revisão.
//
// Mesmo cuidado de McuControllerRealQemuTest: sem toolchain ESP-IDF local, usa flash apagada de
// 4 MiB (MTD válido, sem aplicação real) -- prova que os DOIS processos QEMU reais sobem e continuam
// vivos ao mesmo tempo, não que GPIO funciona ponta-a-ponta (isso já é coberto, com 1 MCU, por
// mcu_blink_long_run quando um firmware real é fornecido). Pula (sai com 0) se o binário real do QEMU
// ou o adapter.dll do plugin não estiverem presentes no caminho esperado.
#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <thread>
#include <vector>
#include "mcu/McuController.hpp"
#include "mcu/McuComponent.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "plugins/PluginRuntime.hpp"
#include "session/SimulationSession.hpp"

using namespace lasecsimul;
using namespace lasecsimul::mcu;

namespace {

int failures = 0;

#define TEST_ASSERT(expr, msg) \
    do { \
        if (!(expr)) { \
            std::fprintf(stderr, "  FALHOU: %s -- %s\n", msg, #expr); \
            failures++; \
        } else { \
            std::fprintf(stderr, "  OK: %s\n", msg); \
        } \
    } while (false)

std::string uniqueArenaName(const char* suffix) {
    return "lasecsimul-mcu-multi-test-" + std::string(suffix) + "-" +
           std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
}

std::filesystem::path createBlankFlash(const char* suffix) {
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / (uniqueArenaName(suffix) + "-flash.bin");
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    const std::vector<char> erasedBlock(64 * 1024, static_cast<char>(0xFF));
    for (int i = 0; i < 64; ++i) out.write(erasedBlock.data(), erasedBlock.size());
    if (!out) throw std::runtime_error("nao foi possivel criar flash vazia de teste");
    return path;
}

// Mesma disciplina de poll-com-timeout de McuControllerRealQemuTest -- corrida real contra um
// processo externo, não uma constante de sleep fixa (achado de CI 2026-07-18 do teste irmão).
bool waitForLogSubstring(const McuController& controller, const std::string& substring,
                          std::chrono::milliseconds timeout = std::chrono::seconds(5)) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    do {
        if (controller.qemuLogs().find(substring) != std::string::npos) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    } while (std::chrono::steady_clock::now() < deadline);
    return controller.qemuLogs().find(substring) != std::string::npos;
}

} // namespace

int main() {
    std::fprintf(stderr, "=== McuMultipleControllersRealQemuTest ===\n");

#ifdef _WIN32
    _putenv_s("LASECSIMUL_NETWORK_MODE", "disabled");
#else
    setenv("LASECSIMUL_NETWORK_MODE", "disabled", 1);
#endif

#ifndef QEMU_REAL_BINARY_PATH
#error "QEMU_REAL_BINARY_PATH precisa ser definido pelo CMakeLists (caminho do qemu-system-xtensa.exe real)"
#endif
#ifndef ESP32_ADAPTER_DLL_PATH
#error "ESP32_ADAPTER_DLL_PATH precisa ser definido pelo CMakeLists (caminho do adapter.dll real)"
#endif
    const char* qemuOverride = std::getenv("LASECSIMUL_TEST_QEMU_BINARY");
    const std::filesystem::path qemuPath =
        (qemuOverride && *qemuOverride) ? std::filesystem::u8path(qemuOverride)
                                        : std::filesystem::path(QEMU_REAL_BINARY_PATH);
    const std::filesystem::path dllPath = ESP32_ADAPTER_DLL_PATH;

    if (!std::filesystem::exists(qemuPath)) {
        std::fprintf(stderr,
                      "PULADO: %s não existe -- este teste exige o fork qemu-simulide compilado "
                      "localmente (ver docs/mvp-limitacoes.md).\n",
                      qemuPath.string().c_str());
        return 0;
    }
    if (!std::filesystem::exists(dllPath)) {
        std::fprintf(stderr,
                      "PULADO: %s não existe -- rode 'npm run build:mcu-adapters' antes deste teste.\n",
                      dllPath.string().c_str());
        return 0;
    }

    plugins::GlobalPluginCache cache;
    std::shared_ptr<plugins::PluginModule> module = cache.loader().loadMcuPlugin(dllPath);
    cache.setActiveMcuModule("espressif.esp32", module);
    plugins::PluginRuntime runtime(cache);

    // Duas instâncias de adaptador INDEPENDENTES -- cada McuController precisa da sua própria (o
    // mesmo padrão que SimulationSession usa pra cada McuComponent real num projeto com 2+ MCUs), não
    // uma reaproveitada entre os dois controllers.
    const std::unique_ptr<IMcuAdapter> adapterA = runtime.createMcuAdapter("espressif.esp32");
    const std::unique_ptr<IMcuAdapter> adapterB = runtime.createMcuAdapter("espressif.esp32");
    TEST_ASSERT(adapterA != nullptr && adapterB != nullptr, "duas instâncias independentes de IMcuAdapter criadas");

    McuController controllerA(*adapterA, qemuPath.string());
    McuController controllerB(*adapterB, qemuPath.string());

    const std::string arenaA = uniqueArenaName("a");
    const std::string arenaB = uniqueArenaName("b");
    TEST_ASSERT(arenaA != arenaB, "nomes de arena gerados para as duas instâncias são distintos");

    const std::filesystem::path flashA = createBlankFlash("a");
    const std::filesystem::path flashB = createBlankFlash("b");

    // Pre-existing gap surfaced by PLAN_MTTCG_VNEXT_B_CAUSALITY.md R1 (explicit -Transport):
    // McuController::start()'s VNEXT_B branch requires a non-zero RuntimeLaunchIdentity
    // (McuController.cpp ~line 303) -- this test only ever exercised LEGACY before that harness
    // flag existed. A and B need distinct runtimeInstanceId, matching how two real McuComponents
    // under one SimulationSession would never share one.
    const RuntimeLaunchIdentity identityA{0xAAAA111122223333ULL, 1, 1};
    const RuntimeLaunchIdentity identityB{0xBBBB111122223333ULL, 2, 1};

    bool startedA = false, startedB = false;
    try {
        controllerA.start(flashA, arenaA, {}, {}, identityA);
        startedA = true;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FALHOU: McuController A start lançou: %s\n", e.what());
    }
    try {
        controllerB.start(flashB, arenaB, {}, {}, identityB);
        startedB = true;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FALHOU: McuController B start lançou: %s\n", e.what());
    }
    TEST_ASSERT(startedA, "primeiro McuController abre arena e inicia processo QEMU real sem lançar");
    TEST_ASSERT(startedB, "segundo McuController abre arena e inicia processo QEMU real sem lançar, com o primeiro ainda ativo");
    // arenaBridge() is the LEGACY-only shared-memory wrapper -- McuController::start()'s VNEXT_B
    // branch never touches it (early return after m_vnextB.start(), McuController.cpp ~line
    // 306-309), so isOpen() is unconditionally false there by design. Check the transport-
    // appropriate side; both controllers share the same process-wide LASECSIMUL_MCU_TRANSPORT.
    const bool usingVnextB = controllerA.vnextBActive();
    const auto arenaOpen = [usingVnextB](const McuController& c) {
        return usingVnextB ? c.vnextBAttachment().running() : c.arenaBridge().isOpen();
    };
    TEST_ASSERT(arenaOpen(controllerA) && arenaOpen(controllerB),
                "as duas arenas/anexos de memória compartilhada estão abertos simultaneamente, sem colisão");

    std::this_thread::sleep_for(std::chrono::milliseconds(500));

    // O ponto central deste teste: as DUAS instâncias precisam estar vivas AO MESMO TEMPO, não uma
    // depois da outra -- prova que arenas/processos independentes realmente coexistem sem interferir.
    const bool aliveA = controllerA.isRunning();
    const bool aliveB = controllerB.isRunning();
    std::fprintf(stderr, "  [info] isRunning() A=%s B=%s (simultaneamente)\n", aliveA ? "true" : "false", aliveB ? "true" : "false");
    TEST_ASSERT(aliveA && aliveB, "os dois processos QEMU reais permanecem vivos ao mesmo tempo");

    // "arena mapped" is LEGACY's own log wording (softmmu/simuliface.c); VNEXT_B prints
    // "vNext-B mapping/events attached" instead (softmmu/vnext_b.c) -- same confirmation, the
    // transport-appropriate substring.
    const char* const mappedSubstring = usingVnextB ? "vNext-B mapping/events attached" : "arena mapped";
    const bool sawArenaA = waitForLogSubstring(controllerA, mappedSubstring);
    const bool sawArenaB = waitForLogSubstring(controllerB, mappedSubstring);
    TEST_ASSERT(sawArenaA && sawArenaB, "os dois processos confirmam nos próprios logs ter mapeado sua arena");

    // Parar A não pode afetar B -- cada McuController/QemuProcessManager é dono só do seu próprio
    // processo e arena.
    controllerA.stop();
    TEST_ASSERT(!controllerA.isRunning(), "McuController A encerra independentemente");
    TEST_ASSERT(controllerB.isRunning(), "McuController B continua rodando, intocado pelo stop() de A");
    TEST_ASSERT(!arenaOpen(controllerA), "arena/anexo A fechado após stop()");
    TEST_ASSERT(arenaOpen(controllerB), "arena/anexo B continua aberto, intocado pelo stop() de A");

    controllerB.stop();
    TEST_ASSERT(!controllerB.isRunning(), "McuController B encerra independentemente");
    TEST_ASSERT(!arenaOpen(controllerB), "arena/anexo B fechado após stop()");

    // Cobertura no nível usado pelo projeto: duas instâncias reais sob a mesma sessão/Core.
    {
        session::SimulationSession session(cache);
        session.registerKnownMcuTypes();
        const uint32_t sessionIndexA = session.addComponent("espressif.esp32", {});
        const uint32_t sessionIndexB = session.addComponent("espressif.esp32", {});
        auto* sessionMcuA = session.mcuComponentForTesting(sessionIndexA);
        auto* sessionMcuB = session.mcuComponentForTesting(sessionIndexB);
        TEST_ASSERT(sessionMcuA != nullptr && sessionMcuB != nullptr,
                    "uma SimulationSession cria duas instancias McuComponent reais");
        if (sessionMcuA && sessionMcuB) {
            TEST_ASSERT(sessionMcuA->runtimeInstanceId() != sessionMcuB->runtimeInstanceId(),
                        "MCUs da mesma sessao recebem runtimeInstanceId distintos");
            const std::string sessionArenaA = uniqueArenaName("session-a");
            const std::string sessionArenaB = uniqueArenaName("session-b");
            TEST_ASSERT(sessionArenaA != sessionArenaB,
                        "nomes de arena gerados por instancia sao distintos dentro da sessao");
            const std::filesystem::path sessionFlashA = createBlankFlash("session-a");
            const std::filesystem::path sessionFlashB = createBlankFlash("session-b");
            try {
                // Replica o lifecycle do Core: publicar/iniciar a sessão antes de carregar firmware.
                session.scheduler().start();
                session.beginExecutionIfNeeded();
                McuDebugOptions sessionDebug;
                sessionDebug.startPaused = false;
                session.loadMcuFirmware(sessionIndexA, sessionFlashA, sessionArenaA, qemuPath.string(), sessionDebug);
                session.loadMcuFirmware(sessionIndexB, sessionFlashB, sessionArenaB, qemuPath.string(), sessionDebug);
                TEST_ASSERT(sessionMcuA->firmwareRunning() && sessionMcuB->firmwareRunning(),
                            "duas MCUs da mesma SimulationSession iniciam QEMU real em paralelo");
                TEST_ASSERT(sessionMcuA->qemuProcessIdForTesting() != 0 &&
                                sessionMcuB->qemuProcessIdForTesting() != 0 &&
                                sessionMcuA->qemuProcessIdForTesting() != sessionMcuB->qemuProcessIdForTesting(),
                            "processos QEMU da mesma sessao tem IDs independentes");
                session.stopMcuFirmware(sessionIndexA);
                TEST_ASSERT(!sessionMcuA->firmwareRunning() && sessionMcuB->firmwareRunning(),
                            "parar uma MCU preserva a outra em execucao");
                session.stopSimulation();
                TEST_ASSERT(!sessionMcuB->firmwareRunning(),
                            "stopSimulation encerra o QEMU restante da mesma sessao");
            } catch (const std::exception& e) {
                std::fprintf(stderr, "FALHOU: fluxo de duas MCUs na SimulationSession: %s\n", e.what());
                ++failures;
                session.stopSimulation();
            }
            std::error_code sessionRemoveError;
            std::filesystem::remove(sessionFlashA, sessionRemoveError);
            std::filesystem::remove(sessionFlashB, sessionRemoveError);
        }
    }

    std::error_code removeError;
    std::filesystem::remove(flashA, removeError);
    std::filesystem::remove(flashB, removeError);

    if (failures == 0) {
        std::fprintf(stderr, "\nTodos os testes passaram.\n");
        return 0;
    }
    std::fprintf(stderr, "\n%d teste(s) FALHARAM.\n", failures);
    return 1;
}
