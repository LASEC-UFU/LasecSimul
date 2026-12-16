#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>

#include "components/passive/Capacitor.hpp"
#include "components/sources/Rail.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "session/SimulationSession.hpp"

using namespace lasecsimul;
using namespace lasecsimul::registry;
using namespace lasecsimul::session;
using namespace lasecsimul::simulation;

namespace {

int failures = 0;

#define CHECK(expr, message) \
    do { \
        if (!(expr)) { \
            std::fprintf(stderr, "FALHOU: %s -- %s\n", message, #expr); \
            ++failures; \
        } \
    } while (false)

void registerFactories(SimulationSession& session) {
    session.components().registerFactory("sources.rail", [](const ComponentParams& params) {
        return std::make_unique<components::Rail>(Pin{"out"}, params.property("voltage", 0.0));
    });
    session.components().registerFactory("passive.capacitor", [](const ComponentParams& params) {
        return std::make_unique<components::Capacitor>(
            std::array<Pin, 2>{Pin{"p1"}, Pin{"p2"}}, params.property("capacitance", 1e-6));
    });
}

void sessionPublishesOnlyAtStoppedBoundaries() {
    plugins::GlobalPluginCache cache;
    SimulationSession session(cache);
    registerFactories(session);

    const uint32_t rail = session.addComponent("sources.rail", {});
    const uint32_t capacitor = session.addComponent("passive.capacitor", {});
    const auto first = session.simulationPlan();
    CHECK(first && first->generation == 1, "sessao parada publica primeira geracao");
    CHECK(first->execution->activeComponents == std::vector<uint32_t>({0, 1}),
          "ativos sao densos e ordenados");
    CHECK(first->execution->reactiveComponents == std::vector<uint32_t>({1}),
          "reativos sao classificados fora do passo");
    CHECK(session.runtimeState().planGeneration == first->generation,
          "RuntimeState fica vinculado a geracao publicada");

    session.scheduler().runUntil(10);
    const TelemetryFrameSnapshot telemetry = session.getTelemetryFrameSnapshot({capacitor});
    CHECK(telemetry.planGeneration == first->generation, "frame referencia exatamente o plano publicado");
    CHECK(telemetry.telemetryGeneration > 0 && telemetry.timestampNs == 10,
          "frame possui geracao monotona e timestamp da fronteira estavel");
    CHECK(telemetry.nodeVoltages && telemetry.componentStates.size() == 1,
          "tensoes e estados pertencem ao mesmo frame imutavel");

    const auto propertyError = session.setProperty(rail, "voltage", PropertyValue{3.3});
    CHECK(!propertyError, "parametro runtime-safe e aceito");
    const auto afterRuntimeProperty = session.simulationPlan();
    CHECK(afterRuntimeProperty == first, "parametro runtime-safe nao recompila plano");

    session.scheduler().start();
    bool structuralChangeRejected = false;
    try {
        (void)session.addComponent("sources.rail", {});
    } catch (const std::runtime_error&) {
        structuralChangeRejected = true;
    }
    const auto whileRunning = session.simulationPlan();
    CHECK(structuralChangeRejected, "mutacao estrutural durante RUN e rejeitada explicitamente");
    CHECK(whileRunning == first, "RUN nunca troca plano publicado");
    CHECK(session.runtimeState().execution.activeComponents.size() == 2,
          "RuntimeState permanece coerente com o plano publicado");
    CHECK(session.pendingPlanDomains() == PlanDomain::None, "rejeicao nao deixa invalidacao parcial");
    session.scheduler().stop();

    const uint32_t addedWhileStopped = session.addComponent("sources.rail", {});
    const auto second = session.simulationPlan();
    CHECK(addedWhileStopped == 2, "mutacao estrutural volta a ser aceita depois do stop");
    CHECK(second && second->generation == first->generation + 1,
          "proxima fronteira parada publica a pendencia");
    CHECK(second->execution->activeComponents == std::vector<uint32_t>({0, 1, 2}),
          "novo plano contem indices atualizados");
    CHECK(session.runtimeState().planGeneration == second->generation,
          "RuntimeState passa a nova geracao somente apos publicacao");
}

void quietCircuitServicesTelemetryRequests() {
    plugins::GlobalPluginCache cache;
    SimulationSession session(cache);
    registerFactories(session);
    (void)session.addComponent("sources.rail", {});
    session.scheduler().runUntil(100);
    session.scheduler().setMaximumTimeStepNs(0);
    session.scheduler().start();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    uint64_t firstGeneration = 0;
    uint64_t latestGeneration = 0;
    while (std::chrono::steady_clock::now() < deadline) {
        try {
            const auto frame = session.getTelemetryFrameSnapshot({});
            if (!firstGeneration) firstGeneration = frame.telemetryGeneration;
            latestGeneration = frame.telemetryGeneration;
            if (latestGeneration > firstGeneration) break;
        } catch (const std::runtime_error&) {}
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    session.scheduler().stop();
    CHECK(firstGeneration > 0 && latestGeneration > firstGeneration,
          "quiet circuit refreshes requested telemetry without an electrical event");
    CHECK(session.scheduler().nowNs() == 100,
          "telemetry refresh does not advance the electrical clock");
}

// Andando, um pedido leva o quadro que o anterior mandou tirar. Pausada, o pedido pode ser o ultimo (o depurador parou
// numa linha): o quadro tem de ser o do instante da pausa, nao o de antes.
void pausedTelemetryIsCurrent() {
    plugins::GlobalPluginCache cache;
    SimulationSession session(cache);
    registerFactories(session);
    (void)session.addComponent("sources.rail", {});
    session.scheduler().setMaximumTimeStepNs(1000);
    session.scheduler().start();
    bool published = false;
    for (int attempt = 0; attempt < 200 && !published; ++attempt) {
        try { (void)session.getTelemetryFrameSnapshot({}); published = true; } catch (const std::runtime_error&) {}
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(published, "telemetria publicada com a simulacao andando");
    std::this_thread::sleep_for(std::chrono::milliseconds(30)); // ninguem pede: o quadro publicado envelhece
    session.scheduler().pause();
    uint64_t pausedNs = session.scheduler().nowNs();
    for (int attempt = 0; attempt < 100; ++attempt) { // o passo em curso termina
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        if (session.scheduler().nowNs() == pausedNs) break;
        pausedNs = session.scheduler().nowNs();
    }
    const TelemetryFrameSnapshot frame = session.getTelemetryFrameSnapshot({});
    CHECK(frame.timestampNs == pausedNs, "com a simulacao pausada, o quadro e' o do instante da pausa");
    session.scheduler().stop();
}

void sessionCompilesAndAdvancesSignalPlan() {
    plugins::GlobalPluginCache cache;
    SimulationSession session(cache);
    SignalGraphDefinition definition;
    SignalBlockDefinition source;
    source.id = "setpoint"; source.kind = SignalBlockKind::Source;
    source.realParameters = {12.5}; source.rate = {5, 0, 0};
    definition.blocks = {source};
    session.setSignalGraph(definition);
    const auto plan = session.simulationPlan();
    CHECK(plan->signal && plan->signal->engine, "sessao publica SignalPlan compilado");
    session.scheduler().runUntil(10);
    CHECK(session.signalRuntime().real(session.signalRuntime().output("setpoint")) == 12.5,
          "stable step avanca o SignalRuntime no tempo virtual");
    CHECK(session.signalRuntime().metrics().rateGroupActivations == 3,
          "Scheduler ativa RateGroup nos deadlines virtuais acumulados");

    SignalGraphDefinition invalid = definition;
    invalid.blocks.front().realParameters.clear();
    bool rejected = false;
    try { session.setSignalGraph(std::move(invalid)); } catch (const std::invalid_argument&) { rejected = true; }
    CHECK(rejected, "grafo invalido e rejeitado antes de alterar o authoring state");
    CHECK(session.simulationPlan() == plan, "falha de compilacao preserva plano publicado");
    session.stopSimulation();
    CHECK(session.signalRuntime().metrics().rateGroupActivations == 0,
          "Stop limpa estado e deadlines do SignalRuntime");
    session.scheduler().runUntil(1);
    CHECK(session.signalRuntime().metrics().rateGroupActivations == 1,
          "restart volta a ativar RateGroups desde tempo virtual zero");
}

void sessionCoordinatesAdaptiveDynamicsAndDiscontinuities() {
    plugins::GlobalPluginCache cache;
    SimulationSession session(cache);
    TransientSettings settings;
    settings.initialStepNs = 100'000'000;
    settings.minimumStepNs = 1'000;
    settings.maximumStepNs = 100'000'000;
    settings.relativeTolerance = 1e-7;
    settings.absoluteTolerance = 1e-10;
    settings.adaptiveTimeStep = true;
    session.setTransientSettings(settings);

    SignalGraphDefinition graph;
    SignalBlockDefinition source;
    source.id = "step"; source.kind = SignalBlockKind::Source; source.realParameters = {1.0};
    source.rate = {1'000'000'000, 0, 0};
    SignalBlockDefinition plant;
    plant.id = "plant"; plant.kind = SignalBlockKind::Fopdt;
    plant.inputs = {{"in", {SignalScalarType::Real, 1}, ""}};
    plant.realParameters = {1.0, 0.05, 0.05, 0.0}; plant.rate = source.rate;
    graph.blocks = {source, plant}; graph.connections = {{"step", "out", "plant", "in", false}};
    session.setSignalGraph(std::move(graph));
    (void)session.simulationPlan();
    CHECK(session.signalRuntime().real(session.signalRuntime().output("step")) == 1.0,
          "publicacao inicializa Source no tempo virtual zero");

    session.scheduler().pause();
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    session.scheduler().runUntil(100'000'000);
    CHECK(session.scheduler().nowNs() == 0 && session.signalRuntime().real(session.signalRuntime().output("plant")) == 0.0,
          "pausa nao usa wall clock nem avanca estado dinamico");
    session.scheduler().resume();
    session.scheduler().runUntil(100'000'000);
    const double expected = 1.0 - std::exp(-1.0);
    CHECK(std::abs(session.signalRuntime().real(session.signalRuntime().output("plant")) - expected) < 2e-3,
          "FOPDT da sessao segue golden depois de resume");
    const auto metrics = session.signalRuntime().metrics();
    CHECK(metrics.acceptedDynamicSteps > 0 && metrics.rejectedDynamicSteps > 0,
          "passos aceitos e rejeitados ficam observaveis");
    CHECK(metrics.discontinuityEvents == 1 && metrics.lastAcceptedDynamicStepNs > 0,
          "DeadTime cria fronteira explicita no Scheduler");
    const SimulationPerformanceSnapshot performance = session.performanceMetrics();
    CHECK(performance.acceptedSignalDynamicSteps == metrics.acceptedDynamicSteps &&
              performance.rejectedSignalDynamicSteps == metrics.rejectedDynamicSteps &&
              performance.signalLastErrorRatio == metrics.lastDynamicErrorRatio,
          "metricas dinamicas sao expostas pelo diagnostico da sessao");
    session.resetPerformanceMetrics();
    CHECK(session.performanceMetrics().acceptedSignalDynamicSteps == 0,
          "reset de performance inclui metricas do SignalRuntime");
}

} // namespace

int main() {
    quietCircuitServicesTelemetryRequests();
    pausedTelemetryIsCurrent();
    sessionPublishesOnlyAtStoppedBoundaries();
    sessionCompilesAndAdvancesSignalPlan();
    sessionCoordinatesAdaptiveDynamicsAndDiscontinuities();
    if (failures == 0) std::printf("SimulationPlan session publication: OK\n");
    return failures == 0 ? 0 : 1;
}
