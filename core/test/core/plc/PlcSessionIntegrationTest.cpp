/**
 * F9.5 -- integracao ponta a ponta PLC <-> SimulationSession/Scheduler: Scheduler event(T) ->
 * InputLatch -> PlcRuntime::scan(T) -> OutputSnapshot -> OutputCommit -> propagacao normal via
 * Signal Engine. Roda contra o driver real `hello` (plc_worker_driver_hello, F9.2) e o double
 * `misbehaving_worker` (F9.4) pros caminhos de falha -- nenhum dos dois depende do binario STruCpp
 * vendorizado, por isso hermetic (mesma logica de PlcRuntimeTest.cpp).
 */
#include <cstdio>
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <cmath>
#include <chrono>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "lasecsimul/Sha256.hpp"
#include "lasecsimul/CausalTrace.hpp"
#include "plc/PlcComponent.hpp"

namespace fs = std::filesystem;
using namespace lasecsimul;
using namespace lasecsimul::session;
using namespace lasecsimul::simulation;
using lasecsimul::Sha256;

namespace {
int failures = 0;
#define CHECK(expr, message) \
    do { if (!(expr)) { std::fprintf(stderr, "FALHOU: %s -- %s\n", message, #expr); ++failures; } } while (false)

fs::path helloWorkerBinary() { return LASECSIMUL_TEST_PLC_WORKER_HELLO_BINARY; }
fs::path misbehavingWorkerBinary() { return LASECSIMUL_TEST_PLC_MISBEHAVING_WORKER_BINARY; }

void setMisbehaveMode(const std::string& mode) {
#if defined(_WIN32)
    _putenv_s("LASECSIMUL_PLC_TEST_MISBEHAVE_MODE", mode.c_str());
#else
    setenv("LASECSIMUL_PLC_TEST_MISBEHAVE_MODE", mode.c_str(), 1);
#endif
}

plc::PlcNativeModule makeHelloModule() {
    plc::PlcNativeModule module;
#if defined(_WIN32)
    module.targetPlatform = "windows";
#elif defined(__APPLE__)
    module.targetPlatform = "darwin";
#else
    module.targetPlatform = "linux";
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
    module.targetArch = "arm64";
#elif defined(_WIN64) || defined(__x86_64__)
    module.targetArch = "x64";
#else
    module.targetArch = "unknown";
#endif
    module.workerProtocolVersion = 1;
    module.programName = "hello";
    module.nativeBinaryRef = helloWorkerBinary().string();
    module.artifactHash = Sha256::hashFile(helloWorkerBinary());
    module.exportedIo = {
        {"di0", "di0", "input", "BOOL"},
        {"do0", "do0", "output", "BOOL"},
    };
    return module;
}

plc::PlcNativeModule makeMisbehavingModule() {
    plc::PlcNativeModule module;
#if defined(_WIN32)
    module.targetPlatform = "windows";
#elif defined(__APPLE__)
    module.targetPlatform = "darwin";
#else
    module.targetPlatform = "linux";
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
    module.targetArch = "arm64";
#elif defined(_WIN64) || defined(__x86_64__)
    module.targetArch = "x64";
#else
    module.targetArch = "unknown";
#endif
    module.workerProtocolVersion = 1;
    module.programName = "hello";
    module.nativeBinaryRef = misbehavingWorkerBinary().string();
    module.artifactHash = Sha256::hashFile(misbehavingWorkerBinary());
    module.exportedIo = {
        {"di0", "di0", "input", "BOOL"},
        {"do0", "do0", "output", "BOOL"},
    };
    return module;
}

/** Grafo minimo do Signal Engine com um `Source` BOOL (valor constante ate a proxima republicacao)
 * como fonte do INPUT do PLC e um `ExternalInput` BOOL como alvo do OUTPUT do PLC -- mesmo papel
 * que um sensor/atuador eletrico real cumpriria (ver `ElectricalSignalBridgeKind`), aqui isolado do
 * dominio eletrico pra testar so a ligacao PLC<->Signal Engine. */
SignalGraphDefinition makeGraph(bool sourceValue) {
    // `SignalRate::periodNs` default e' 1 (1 NANOSSEGUNDO) -- sem fixar uma taxa explicita aqui,
    // estes blocos reativariam a cada 1ns simulado, tornando `runUntil()` ate 100ms
    // computacionalmente inviavel (~1e8 reativacoes) e parecendo um hang. 10ms e' mais grosso que
    // qualquer coisa que este teste precisa resolver (so' testa o valor corrente do bloco, nao
    // dinamica temporal do proprio Signal Engine).
    constexpr SignalRate kTestRate{10'000'000, 0, 0};
    SignalGraphDefinition graph;
    SignalBlockDefinition source;
    source.id = "src_di0";
    source.kind = SignalBlockKind::Source;
    source.output = SignalPortDefinition{"out", {SignalScalarType::Bool, 1}, ""};
    source.boolParameters = {static_cast<uint8_t>(sourceValue ? 1 : 0)};
    source.rate = kTestRate;
    graph.blocks.push_back(source);

    SignalBlockDefinition target;
    target.id = "plc_do0_target";
    target.kind = SignalBlockKind::ExternalInput;
    target.output = SignalPortDefinition{"out", {SignalScalarType::Bool, 1}, ""};
    target.boolParameters = {0};
    target.rate = kTestRate;
    graph.blocks.push_back(target);
    return graph;
}

std::vector<PlcIoBindingRequest> standardBindings() {
    return {{"di0", "src_di0"}, {"do0", "plc_do0_target"}};
}

class PlcElectricalTestMatrix final : public MnaMatrixView {
public:
    void addConductance(const Pin&, const Pin&, double) override {}
    void addCurrent(const Pin&, const Pin&, double) override {}
    void addVoltageSource(const Pin&, const Pin&, double) override {}
    void addConductanceToGround(const Pin& pin, double siemens) override { conductance[pin.id] += siemens; }
    void addCurrentToGround(const Pin& pin, double amperes) override { current[pin.id] += amperes; }
    double getNodeVoltage(const Pin& pin) const override {
        const auto found = voltage.find(pin.id); return found == voltage.end() ? 0.0 : found->second;
    }
    double getBranchCurrent() const override { return 0.0; }
    std::unordered_map<std::string, double> voltage, conductance, current;
};

void plcPinsBridgeDirectlyToTheElectricalDomain() {
    plc::PlcComponent component;
    component.loadArtifact(makeHelloModule());
    PlcElectricalTestMatrix matrix;
    matrix.voltage["di0"] = 5.0;
    component.stamp(matrix);
    plc::PlcScanRequest request;
    component.appendElectricalInputs(request, {});
    CHECK(request.inputs["DI0"] == "TRUE", "entrada BOOL do PLC deve amostrar nivel eletrico acima do limiar");
    CHECK(component.commitElectricalOutputs({{"DO0", "TRUE"}}), "primeiro commit eletrico de saida deve marcar mudanca");
    matrix.current.clear(); matrix.conductance.clear();
    component.stamp(matrix);
    CHECK(std::abs(matrix.current["do0"] / matrix.conductance["do0"] - 5.0) < 1e-12,
          "saida BOOL do PLC deve dirigir 5 V no pino exportado");
}

void plcBlockWithoutArtifactHasZeroPins() {
    plugins::GlobalPluginCache cache;
    SimulationSession session(cache);
    const uint32_t idx = session.addComponent("plc.instance", {});
    const auto plan = session.simulationPlan();
    CHECK(session.netlist().pinSlotsOf(idx).empty(), "PLC sem artefato deve ter zero pinos no Netlist");
    CHECK(plan->plc && plan->plc->instances.size() == 1, "PlcPlan deve conter a instancia mesmo sem artefato");
    CHECK(!plan->plc->instances[0].artifact, "instancia sem artefato carregado deve reportar artifact nulo no plano");
}

void loadingArtifactCreatesExactExportedIoPins() {
    plugins::GlobalPluginCache cache;
    SimulationSession session(cache);
    const uint32_t idx = session.addComponent("plc.instance", {});
    session.loadPlcArtifact(idx, makeHelloModule());
    const auto& slots = session.netlist().pinSlotsOf(idx);
    CHECK(slots.size() == 2, "artefato hello.st exporta exatamente 2 I/O (di0, do0)");
    CHECK(slots.find("di0") != slots.end() && slots.find("do0") != slots.end(),
          "pinos devem usar o ioId exato do artefato (di0/do0)");

    session.loadPlcArtifact(idx, std::nullopt);
    CHECK(session.netlist().pinSlotsOf(idx).empty(), "descarregar o artefato deve voltar a zero pinos");
}

void cyclicTaskUnionSchedulesScansAtEveryVirtualBoundary() {
    plugins::GlobalPluginCache cache;
    SimulationSession session(cache);
    const uint32_t idx = session.addComponent("plc.instance", {});
    plc::PlcNativeModule module = makeHelloModule();
    module.configurationName = "CFG";
    module.taskTable = {{"FAST", 5'000'000, 2}, {"SLOW", 10'000'000, 1}};
    module.programInstances = {{"HELLO_FAST", "FAST", "hello"}, {"HELLO_SLOW", "SLOW", "hello"}};
    session.loadPlcArtifact(idx, std::move(module));
    session.setPlcTaskIntervalNs(idx, 100'000'000); // fallback deve ser ignorado se o artefato tem tabela de tasks.
    (void)session.simulationPlan();

    session.scheduler().runUntil(22'000'000);
    CHECK(session.plcLastAcceptedScanTimeNs(idx) == 20'000'000,
          "Core deve agendar a união dos vencimentos de 5 ms e 10 ms, sem usar o fallback de 100 ms");
}

void eventTaskRunsOnlyOnRisingBoolInputEdgeWithoutPolling() {
    plugins::GlobalPluginCache cache;
    SimulationSession session(cache);
    const uint32_t idx = session.addComponent("plc.instance", {});
    auto module = makeHelloModule();
    module.configurationName = "CFG";
    module.taskTable = {{"ON_DI0", 0, 1, "DI0"}};
    session.loadPlcArtifact(idx, std::move(module));
    session.setPlcIoBindings(idx, standardBindings());
    session.setSignalGraph(makeGraph(false));
    (void)session.simulationPlan();
    session.scheduler().runUntil(10'000'000);
    CHECK(session.plcRuntimeState(idx) == plc::PlcRuntimeState::Stopped,
          "event-only PLC must not start a periodic fallback worker while its BOOL event is low");

    session.setSignalGraph(makeGraph(true));
    session.setPlcIoBindings(idx, standardBindings());
    (void)session.simulationPlan();
    session.scheduler().runUntil(20'000'000);
    CHECK(session.plcRuntimeState(idx) == plc::PlcRuntimeState::Ready,
          "rising BOOL input edge dispatches the configured event task");
    CHECK(session.plcLastAcceptedScanTimeNs(idx) >= 10'000'000,
          "event activation carries the stable virtual timestamp into the worker");
}

void traceOffDoesNotAllocatePerPlcTraceBuffers() {
    const auto& recorder = trace::Recorder::instance();
    if (recorder.mode() == trace::Mode::Off) {
        CHECK(recorder.capacity() == 0, "trace OFF mantém o buffer causal global ausente; PLC não adiciona buffer por instância");
        CHECK(recorder.written() == 0, "trace OFF não registra eventos de PLC");
    }
}

void inputLatchAndOutputCommitFlowThroughSignalEngine() {
    plugins::GlobalPluginCache cache;
    SimulationSession session(cache);
    const uint32_t idx = session.addComponent("plc.instance", {});
    session.loadPlcArtifact(idx, makeHelloModule());
    session.setPlcIoBindings(idx, standardBindings());
    session.setPlcTaskIntervalNs(idx, 100'000'000); // 100ms -- TON (PT=500ms) fecha em poucos scans.
    session.setSignalGraph(makeGraph(/*sourceValue=*/false));
    const auto plan = session.simulationPlan();
    CHECK(plan->plc->instances[0].ioBindings.size() == 2, "ambos os I/O devem ter uma entrada de binding");

    const auto engine = plan->signal->engine;
    const auto outputSlot = SignalCompiler::output(engine, "plc_do0_target");

    // t=100ms: DI0=FALSE (fonte constante) -- primeiro scan, sem borda de subida ainda.
    session.scheduler().runUntil(100'000'000);
    CHECK(session.plcRuntimeState(idx) == plc::PlcRuntimeState::Ready, "primeiro scan deve deixar o runtime Ready");
    CHECK(!session.signalRuntime().boolean(outputSlot), "DO0 deve permanecer FALSE sem borda de subida em DI0");

    // Muda a fonte pra TRUE (precisa recompilar o Signal Engine -- sessao ja esta "parada" no
    // sentido de isRunning(), runUntil() sincrono nao seta isso) e forca o PlcPlan a re-resolver o
    // SignalSlotHandle contra o grafo recompilado (setPlcIoBindings com os MESMOS pedidos, so pra
    // disparar PlanDomain::Plc de novo -- nao depende de handles antigos permanecerem validos por
    // coincidencia de offset entre recompilacoes).
    session.setSignalGraph(makeGraph(/*sourceValue=*/true));
    session.setPlcIoBindings(idx, standardBindings());
    const auto planAfterEdge = session.simulationPlan();
    const auto engineAfterEdge = planAfterEdge->signal->engine;
    const auto outputSlotAfterEdge = SignalCompiler::output(engineAfterEdge, "plc_do0_target");

    // t=200ms: DI0 vira TRUE -- borda de subida, TON comeca a contar, ainda nao decorreu 500ms.
    session.scheduler().runUntil(200'000'000);
    CHECK(!session.signalRuntime().boolean(outputSlotAfterEdge), "TON nao deve fechar imediatamente na borda");

    // t=300ms..700ms: continua TRUE -- em t=700ms ja decorreram 500ms desde a borda (200ms).
    session.scheduler().runUntil(700'000'000);
    CHECK(session.signalRuntime().boolean(outputSlotAfterEdge),
          "DO0 deve ficar TRUE assim que o TON completa 500ms desde a borda -- prova InputLatch->scan->OutputCommit"
          " propagando pela infraestrutura normal do Signal Engine");
}

void pauseNeverAdvancesPlcTimeOrRunsNewScans() {
    plugins::GlobalPluginCache cache;
    SimulationSession session(cache);
    const uint32_t idx = session.addComponent("plc.instance", {});
    session.loadPlcArtifact(idx, makeHelloModule());
    session.setPlcIoBindings(idx, standardBindings());
    session.setPlcTaskIntervalNs(idx, 50'000'000);
    session.setSignalGraph(makeGraph(false));
    (void)session.simulationPlan();

    session.scheduler().pause();
    session.scheduler().runUntil(1'000'000'000); // 1s -- 20 scans caberiam se pause nao bloqueasse.
    CHECK(session.scheduler().nowNs() == 0, "pausa nunca avanca o relogio simulado (nem pro PLC)");

    session.scheduler().resume();
    session.scheduler().runUntil(50'000'000);
    CHECK(session.scheduler().nowNs() == 50'000'000, "resume deve retomar o avanco normal do tempo");
    CHECK(session.plcRuntimeState(idx) == plc::PlcRuntimeState::Ready, "o primeiro scan so' deve ocorrer apos resume");
}

void faultedInstanceDoesNotAffectAnother() {
    plugins::GlobalPluginCache cache;
    SimulationSession session(cache);

    setMisbehaveMode("hang");
    const uint32_t faulty = session.addComponent("plc.instance", {});
    session.loadPlcArtifact(faulty, makeMisbehavingModule());
    session.setPlcTaskIntervalNs(faulty, 10'000'000);
    // PlcComponent constroi seu proprio PlcRuntime com PlcRuntimeOptions default (timeout de scan
    // 5s) -- nao configuravel por instancia ainda nesta rodada, ver relatorio F9.5.

    const uint32_t healthy = session.addComponent("plc.instance", {});
    session.loadPlcArtifact(healthy, makeHelloModule());
    session.setPlcIoBindings(healthy, standardBindings());
    session.setPlcTaskIntervalNs(healthy, 10'000'000);
    session.setSignalGraph(makeGraph(false));
    (void)session.simulationPlan();

    // O worker "hang" nao responde ao SCAN -- estoura o timeout default do PlcRuntime (5s), entao
    // avancamos alem disso pra garantir que o evento de scan da instancia com defeito realmente
    // processou (e faultou) antes de checarmos o resultado.
    session.scheduler().runUntil(6'000'000'000ull);
    CHECK(session.plcRuntimeState(faulty) == plc::PlcRuntimeState::Faulted,
          "instancia presa em timeout deve ficar Faulted");
    CHECK(session.plcRuntimeState(healthy) == plc::PlcRuntimeState::Ready,
          "instancia saudavel deve continuar Ready mesmo com outra instancia faultada -- Core sobrevive");
}

void artifactReloadOrphansStaleBindingsAndKeepsFreshOnes() {
    plugins::GlobalPluginCache cache;
    SimulationSession session(cache);
    const uint32_t idx = session.addComponent("plc.instance", {});
    session.loadPlcArtifact(idx, makeHelloModule());
    session.setSignalGraph(makeGraph(false));
    session.setPlcIoBindings(idx, {{"di0", "src_di0"}, {"do0", "plc_do0_target"}, {"stale_var", "somewhere"}});
    const auto plan = session.simulationPlan();
    const PlcInstancePlan& instance = plan->plc->instances[0];
    CHECK(instance.orphanedBindingRequests.size() == 1 && instance.orphanedBindingRequests[0] == "stale_var",
          "um pedido de binding pra um ioId que nao existe no artefato deve ficar diagnosticavel, nao aplicado silenciosamente");
    bool foundDi0Bound = false;
    for (const PlcIoBinding& binding : instance.ioBindings) {
        if (binding.ioId == "di0") { foundDi0Bound = binding.signalBlockId == "src_di0"; }
    }
    CHECK(foundDi0Bound, "o pedido de binding que corresponde a um ioId real deve ser aplicado normalmente");
}

void multipleIndependentInstancesNeverInterfereEvenAtTheSameTimestamp() {
    plugins::GlobalPluginCache cache;
    SimulationSession session(cache);

    const uint32_t a = session.addComponent("plc.instance", {});
    session.loadPlcArtifact(a, makeHelloModule());
    session.setPlcIoBindings(a, standardBindings());
    session.setPlcTaskIntervalNs(a, 100'000'000); // mesmo intervalo que b -- ambos agendados pro MESMO m_nowNs.

    const uint32_t b = session.addComponent("plc.instance", {});
    session.loadPlcArtifact(b, makeHelloModule());
    session.setPlcIoBindings(b, standardBindings());
    session.setPlcTaskIntervalNs(b, 100'000'000);

    session.setSignalGraph(makeGraph(false));
    (void)session.simulationPlan();

    // Duas instancias PLC diferentes agendadas pro MESMO timestamp (100ms, 200ms, ...) -- cada uma
    // e' uma task/relogio PlcRuntime independente, entao nao ha conflito (ver relatorio F9.5,
    // secao "Tempo": o contrato de timestamp estritamente crescente vale POR INSTANCIA, nao
    // globalmente -- eventos diferentes no mesmo m_nowNs sao normais).
    session.scheduler().runUntil(500'000'000);
    CHECK(session.plcRuntimeState(a) == plc::PlcRuntimeState::Ready, "instancia A deve seguir Ready");
    CHECK(session.plcRuntimeState(b) == plc::PlcRuntimeState::Ready, "instancia B deve seguir Ready");
    CHECK(session.scheduler().nowNs() == 500'000'000, "avanco normal do tempo com duas instancias no mesmo calendario");
    const RuntimeLaunchIdentity identityA = session.plcRuntimeIdentity(a);
    const RuntimeLaunchIdentity identityB = session.plcRuntimeIdentity(b);
    CHECK(identityA.sessionExecutionId != 0 && identityA.sessionExecutionId == identityB.sessionExecutionId,
          "PLC workers de uma execução compartilham sessionExecutionId nao-zero");
    CHECK(identityA.runtimeInstanceId != identityB.runtimeInstanceId && identityA.launchGeneration == 1 && identityB.launchGeneration == 1,
          "PLC workers simultaneos recebem runtimeInstanceId distintos e primeira launchGeneration");

    session.stopSimulation();
    session.scheduler().runUntil(100'000'000);
    const RuntimeLaunchIdentity restartedA = session.plcRuntimeIdentity(a);
    const RuntimeLaunchIdentity restartedB = session.plcRuntimeIdentity(b);
    CHECK(restartedA.sessionExecutionId != identityA.sessionExecutionId && restartedA.sessionExecutionId == restartedB.sessionExecutionId,
          "stop + nova execucao PLC gera novo sessionExecutionId compartilhado");
    CHECK(restartedA.runtimeInstanceId == identityA.runtimeInstanceId && restartedB.runtimeInstanceId == identityB.runtimeInstanceId &&
          restartedA.launchGeneration == 2 && restartedB.launchGeneration == 2,
          "relaunch preserva runtimeInstanceId e incrementa launchGeneration sem reuso");
}

void repeatedAddRemoveLeavesNoDanglingSchedule() {
    plugins::GlobalPluginCache cache;
    SimulationSession session(cache);
    for (int i = 0; i < 5; ++i) {
        const uint32_t idx = session.addComponent("plc.instance", {});
        session.loadPlcArtifact(idx, makeHelloModule());
        session.setPlcIoBindings(idx, standardBindings());
        session.setPlcTaskIntervalNs(idx, 10'000'000);
        session.setSignalGraph(makeGraph(false));
        (void)session.simulationPlan();
        session.scheduler().runUntil(session.scheduler().nowNs() + 10'000'000);
        session.removeComponent(idx);
    }
    bool threwForRemoved = false;
    try {
        (void)session.plcRuntimeState(4);
    } catch (const std::invalid_argument&) {
        // Nota: removeComponent() destroi a instancia (m_componentInstances[idx].reset()) mas nao
        // encolhe o vetor -- o slot fica nulo. plcRuntimeState() trata isso como "componente
        // inexistente", nao crasha.
        threwForRemoved = true;
    }
    CHECK(threwForRemoved, "consultar uma instancia removida deve lancar, nunca reler um PlcComponent destruido");
    // Nota: o Scheduler (priority_queue, sem API de cancelamento -- mesmo design ja aceito pra
    // m_signalBoundaryScheduledNs) pode continuar com o EVENTO BRUTO de um scan auto-reagendado
    // ainda pendente na fila depois de removeComponent(); isso e' inofensivo por construcao --
    // scheduleOnePlcScanUnlocked() bump a geracao por componentIndex em removeComponentUnlocked(),
    // entao quando esse evento obsoleto eventualmente disparar ele vira um no-op verificavel
    // (checagem de geracao falha, nunca chama runPlcScanUnlocked de novo). Nao afirmamos
    // pendingEventCount()==0 aqui -- isso testaria um detalhe de implementacao da fila, nao a
    // garantia comportamental real (nenhum SCAN indevido acontece), que ja e' coberta acima por
    // "consultar uma instancia removida deve lancar" repetido em loop sem nunca crashar/vazar.
}

std::pair<bool, uint64_t> runEquivalentProfile(resources::ResourceProfile profile, bool stepped = false) {
    plugins::GlobalPluginCache cache;
    SimulationSession session(cache, 64, resources::ResourceGovernor::forProfile(profile, 8));
    const uint32_t idx = session.addComponent("plc.instance", {});
    session.loadPlcArtifact(idx, makeHelloModule());
    session.setPlcIoBindings(idx, standardBindings());
    session.setPlcTaskIntervalNs(idx, 100'000'000);
    session.setSignalGraph(makeGraph(true));
    const auto plan = session.simulationPlan();
    const auto output = SignalCompiler::output(plan->signal->engine, "plc_do0_target");
    if (stepped) {
        for (int i = 0; i < 7; ++i) session.scheduler().step(100'000'000);
    } else session.scheduler().runUntil(700'000'000);
    return {session.signalRuntime().boolean(output), session.scheduler().nowNs()};
}

void desktopAndSharedHostPreservePlcSemantics() {
    const auto desktop = runEquivalentProfile(resources::ResourceProfile::Desktop);
    const auto shared = runEquivalentProfile(resources::ResourceProfile::SharedHost);
    const auto stepped = runEquivalentProfile(resources::ResourceProfile::Desktop, true);
    CHECK(desktop == shared, "o mesmo artefato PLC deve ter resultado e tempo equivalentes nos dois perfis");
    CHECK(desktop == stepped, "scan PLC deve produzir o mesmo resultado em avanço headless e em passos explícitos");
    CHECK(desktop.first && desktop.second == 700'000'000,
          "cenario de equivalencia deve realmente completar o TON e o tempo virtual esperado");
}

std::vector<bool> runWithPlcWorkerCount(size_t workerCount) {
    plugins::GlobalPluginCache cache;
    SimulationSession session(cache);
    std::vector<uint32_t> components;
    SignalGraphDefinition graph;
    constexpr SignalRate testRate{10'000'000, 0, 0};
    components.reserve(workerCount);
    for (size_t i = 0; i < workerCount; ++i) {
        const uint32_t index = session.addComponent("plc.instance", {});
        session.loadPlcArtifact(index, makeHelloModule());
        const std::string suffix = std::to_string(i);
        const std::string sourceId = "src_di0_" + suffix;
        const std::string targetId = "plc_do0_target_" + suffix;
        SignalBlockDefinition source;
        source.id = sourceId;
        source.kind = SignalBlockKind::Source;
        source.output = SignalPortDefinition{"out", {SignalScalarType::Bool, 1}, ""};
        source.boolParameters = {1};
        source.rate = testRate;
        graph.blocks.push_back(source);
        SignalBlockDefinition target;
        target.id = targetId;
        target.kind = SignalBlockKind::ExternalInput;
        target.output = SignalPortDefinition{"out", {SignalScalarType::Bool, 1}, ""};
        target.boolParameters = {0};
        target.rate = testRate;
        graph.blocks.push_back(target);
        session.setPlcIoBindings(index, {{"di0", sourceId}, {"do0", targetId}});
        session.setPlcTaskIntervalNs(index, 50'000'000);
        components.push_back(index);
    }
    session.setSignalGraph(std::move(graph));
    const auto plan = session.simulationPlan();
    std::vector<std::string> outputIds;
    outputIds.reserve(workerCount);
    for (size_t i = 0; i < workerCount; ++i)
        outputIds.push_back("plc_do0_target_" + std::to_string(i));
    session.scheduler().runUntil(700'000'000);
    CHECK(session.scheduler().nowNs() == 700'000'000, "frota PLC avança no tempo virtual ao ponto de coleta");
    std::vector<bool> outputs;
    outputs.reserve(workerCount);
    for (size_t i = 0; i < components.size(); ++i) {
        const auto outputSlot = SignalCompiler::output(plan->signal->engine, outputIds[i]);
        const bool output = session.signalRuntime().boolean(outputSlot);
        outputs.push_back(output);
        CHECK(output && session.plcLastAcceptedScanTimeNs(components[i]) == 700'000'000,
              "workers com a mesma entrada e horizonte virtual publicam a mesma saída e timestamp");
    }
    session.stopSimulation();
    return outputs;
}

void plcResultsAreStableAcrossOneTwoAndManyWorkers() {
    const auto one = runWithPlcWorkerCount(1);
    const auto two = runWithPlcWorkerCount(2);
    const auto many = runWithPlcWorkerCount(5);
    CHECK(one.size() == 1 && two.size() == 2 && many.size() == 5,
          "o cenário cobre uma, duas e cinco instâncias de worker PLC");
    CHECK(std::all_of(one.begin(), one.end(), [](bool value) { return value; }) &&
          std::all_of(two.begin(), two.end(), [](bool value) { return value; }) &&
          std::all_of(many.begin(), many.end(), [](bool value) { return value; }),
          "o resultado funcional permanece idêntico ao variar a quantidade de workers PLC");
}

std::pair<bool, bool> runLivePlcAtRate(double rate) {
    plugins::GlobalPluginCache cache;
    SimulationSession session(cache);
    const uint32_t idx = session.addComponent("plc.instance", {});
    session.loadPlcArtifact(idx, makeHelloModule());
    session.setPlcIoBindings(idx, standardBindings());
    session.setPlcTaskIntervalNs(idx, 100'000'000);
    session.setSignalGraph(makeGraph(true));
    const auto plan = session.simulationPlan();
    const auto output = SignalCompiler::output(plan->signal->engine, "plc_do0_target");
    session.scheduler().setRealTimeRate(rate);
    session.scheduler().start();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (session.scheduler().nowNs() < 800'000'000 && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const bool reached = session.scheduler().nowNs() >= 800'000'000;
    session.scheduler().stop();
    const bool value = session.signalRuntime().boolean(output);
    session.stopSimulation();
    return {reached, value};
}

void timersMatchInRealtimeAndAcceleratedSchedulerModes() {
    const auto realtime = runLivePlcAtRate(1.0);
    const auto accelerated = runLivePlcAtRate(100.0);
    CHECK(realtime.first && accelerated.first, "scheduler realtime e acelerado chegam ao mesmo horizonte virtual");
    CHECK(realtime.second && accelerated.second, "TON PLC produz a mesma saída nos modos realtime e acelerado");
}

struct PacedPlcSample {
    uint64_t timestamp;
    int64_t scanTimestamp;
    bool output;
    bool operator==(const PacedPlcSample&) const = default;
};

std::vector<PacedPlcSample> runPacedPlcTrace(double rate, bool changeRate) {
    plugins::GlobalPluginCache cache;
    SimulationSession session(cache);
    const uint32_t idx = session.addComponent("plc.instance", {});
    session.loadPlcArtifact(idx, makeHelloModule());
    session.setPlcIoBindings(idx, standardBindings());
    session.setPlcTaskIntervalNs(idx, 100'000'000);
    session.setSignalGraph(makeGraph(true));
    const auto plan = session.simulationPlan();
    const auto output = SignalCompiler::output(plan->signal->engine, "plc_do0_target");
    auto& scheduler = session.scheduler();
    scheduler.setMaximumTimeStepNs(1'000'000);
    scheduler.setRealTimeRate(rate);
    std::vector<PacedPlcSample> samples;
    std::atomic<unsigned> completed{0};
    static constexpr double rates[] = {1, 1.5, 2, 2.5, 3, 0, 1.5, 1};
    for (unsigned i = 1; i <= 8; ++i) {
        // Read after the scan boundary so the sample includes OutputCommit.
        // The same timeline is used at every host rate; no runUntil bypasses pacing.
        scheduler.scheduleAt(i * 100'000'000ULL + 1, [&, i] {
            samples.push_back({scheduler.nowNs(), session.plcLastAcceptedScanTimeNs(idx),
                               session.signalRuntime().boolean(output)});
            if (changeRate && i < 8) scheduler.setRealTimeRate(rates[i]);
            if (i == 4 || i == 8) scheduler.pause();
            completed.store(i, std::memory_order_release);
        });
    }
    scheduler.start();
    const auto waitFor = [&](unsigned count) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (completed.load(std::memory_order_acquire) < count &&
               std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return completed.load(std::memory_order_acquire) >= count;
    };
    const bool paused = waitFor(4);
    CHECK(paused, "paced PLC reaches its virtual pause boundary");
    if (paused) {
        const auto before = scheduler.nowNs();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        CHECK(scheduler.isPaused() && scheduler.nowNs() == before &&
              completed.load(std::memory_order_acquire) == 4,
              "pause preserves PLC/sample virtual time at every requested speed");
        scheduler.resume();
        CHECK(waitFor(8), "paced PLC resumes through every remaining scan/sample");
    }
    scheduler.stop();
    session.stopSimulation();
    CHECK(samples.size() == 8, "no PLC samples skipped at fixed speed or Livre");
    for (size_t i = 0; i < samples.size(); ++i) {
        CHECK(samples[i].timestamp == (i + 1) * 100'000'000ULL + 1,
              "PLC consumer samples retain exact virtual timestamps and order");
        CHECK(samples[i].scanTimestamp == (i + 1) * 100'000'000ULL,
              "worker scan time is independent of host pacing");
        CHECK(samples[i].output == (i >= 5),
              "TON completes 500ms after the initial true scan, at every host speed");
        std::printf("PLC_SAMPLE rate=%.2f dynamic=%d t=%llu scan=%lld value=%d\n",
                    rate, changeRate, static_cast<unsigned long long>(samples[i].timestamp),
                    static_cast<long long>(samples[i].scanTimestamp), samples[i].output);
    }
    std::printf("PLC_PACING rate=%.2f dynamic=%d samples=%zu pause=%d\n",
                rate, changeRate, samples.size(), paused);
    return samples;
}

void requestedSpeedsPreservePlcSamplesAndTimerSemantics() {
    const auto reference = runPacedPlcTrace(1, false);
    for (double rate : {1.5, 2.0, 2.5, 3.0, 0.0})
        CHECK(runPacedPlcTrace(rate, false) == reference,
              "five fixed factors and Livre produce identical PLC sample traces");
    CHECK(runPacedPlcTrace(1, true) == reference,
          "live speed changes preserve the same PLC timer/output/sample trace");
}

void resetWhileSchedulerRunsUsesTheCommandQueue() {
    plugins::GlobalPluginCache cache;
    SimulationSession session(cache);
    const uint32_t idx = session.addComponent("plc.instance", {});
    session.loadPlcArtifact(idx, makeHelloModule());
    session.setPlcIoBindings(idx, standardBindings());
    session.setPlcTaskIntervalNs(idx, 100'000'000);
    session.setSignalGraph(makeGraph(false));
    (void)session.simulationPlan();
    session.scheduler().start();
    session.plcReset(idx); // must be drained by the running scheduler, never paused before enqueue.
    const auto state = session.scheduler().synchronized([&] { return session.plcRuntimeState(idx); });
    CHECK(state == plc::PlcRuntimeState::Ready,
          "reset enfileirado durante Run deve recriar o worker sem deadlock");
    session.stopSimulation();
}

} // namespace

int main() {
    plcBlockWithoutArtifactHasZeroPins();
    loadingArtifactCreatesExactExportedIoPins();
    cyclicTaskUnionSchedulesScansAtEveryVirtualBoundary();
    eventTaskRunsOnlyOnRisingBoolInputEdgeWithoutPolling();
    traceOffDoesNotAllocatePerPlcTraceBuffers();
    plcPinsBridgeDirectlyToTheElectricalDomain();
    inputLatchAndOutputCommitFlowThroughSignalEngine();
    pauseNeverAdvancesPlcTimeOrRunsNewScans();
    faultedInstanceDoesNotAffectAnother();
    artifactReloadOrphansStaleBindingsAndKeepsFreshOnes();
    multipleIndependentInstancesNeverInterfereEvenAtTheSameTimestamp();
    repeatedAddRemoveLeavesNoDanglingSchedule();
    desktopAndSharedHostPreservePlcSemantics();
    plcResultsAreStableAcrossOneTwoAndManyWorkers();
    timersMatchInRealtimeAndAcceleratedSchedulerModes();
    requestedSpeedsPreservePlcSamplesAndTimerSemantics();
    resetWhileSchedulerRunsUsesTheCommandQueue();
    if (failures == 0) std::printf("PLC <-> SimulationSession/Scheduler integration (F9.5): OK\n");
    return failures == 0 ? 0 : 1;
}
