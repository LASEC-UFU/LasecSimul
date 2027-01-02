#include "SimulationSession.hpp"
#include "../protocols/HartCommunicationComponent.hpp"
#include "../components/bridges/SignalBridges.hpp"
#include "../components/connectors/SignalTunnel.hpp"
#include "../components/connectors/Tunnel.hpp"
#include "../components/control/SignalMathBlock.hpp"
#include "../components/control/ManualSignalSlider.hpp"
#include "../components/control/SignalConstant.hpp"
#include "../python/PythonProgramBlock.hpp"
#include "../components/blocks/LibraryBlock.hpp"
#include "../components/meters/Oscope.hpp"
#include "../components/outputs/AudioOut.hpp"
#include "../components/meters/LogicAnalyzer.hpp"
#include "../components/sources/Clock.hpp"
#include <array>
#include <algorithm>
#include <cmath>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <optional>
#include <random>
#include <span>
#include <stdexcept>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <nlohmann/json.hpp>
#include "../fpga/FpgaComponent.hpp"
#include "../mcu/ConsumerTrace.hpp"
#include "../mcu/McuComponent.hpp"
#include "../plc/PlcComponent.hpp"
#include "lasecsimul/qemu_arena_abi.h"
#include "lasecsimul/CausalTrace.hpp"
#include "simulation/SettleProvenance.hpp"
#include "../mcu/qemu/QemuArenaBridge.hpp"

namespace lasecsimul::session {

namespace {
std::optional<ComponentTelemetryHistoryStats> instrumentHistoryStats(const IComponentModel* component) {
    const auto convert=[](const auto& s) {
        auto result=ComponentTelemetryHistoryStats{s.totalRecorded,s.overwritten,s.cleared,s.clockRewinds,
            s.explicitResets,s.sampleIntervalNs,s.oldestNs,s.latestNs,s.bufferedSamples,
            s.generation,s.fromSeq,s.toSeq,s.sealedToSeq,s.channels,s.vectorHistory};
        if constexpr(requires {s.sampleRateHz;})result.sampleRateHz=s.sampleRateHz;
        return result;
    };
    if(const auto* scope=dynamic_cast<const components::Oscope*>(component)) return convert(scope->historyStats());
    if(const auto* analyzer=dynamic_cast<const components::LogicAnalyzer*>(component)) return convert(analyzer->historyStats());
    if(const auto* audio=dynamic_cast<const components::AudioOut*>(component)) return convert(audio->historyStats());
    return std::nullopt;
}
// Abaixo disso, duas tensões são consideradas "a mesma" — evita reativar listeners por ruído de
// ponto flutuante quando um grupo resolve para um valor numericamente idêntico ao anterior.
constexpr double kVoltageEpsilon = 1e-9;

// LASECSIMUL_INDEPENDENT_PINS=0: os pinos de um componente voltam a juntar as redes deles num grupo só, como antes
// de IComponentModel::pinsElectricallyIndependent (diagnóstico: a solução tem de ser a mesma nos dois modos).
bool independentPinsAllowed() {
    static const bool allowed = [] {
        const char* value = std::getenv("LASECSIMUL_INDEPENDENT_PINS");
        return !(value && std::string_view(value) == "0");
    }();
    return allowed;
}

// LASECSIMUL_GROUND_REFERENCE=0: o nó do terra volta a ser uma incógnita presa por 1e9 S (IComponentModel::isGroundReference).
bool groundReferenceAllowed() {
    static const bool allowed = [] {
        const char* value = std::getenv("LASECSIMUL_GROUND_REFERENCE");
        return !(value && std::string_view(value) == "0");
    }();
    return allowed;
}

// Mesmo papel do Simulator::m_maxNlstp do SimulIDE — limite de rounds em que o settle-loop é
// mantido vivo só por componente não-linear não convergido, pra nunca girar pra sempre. Contador
// global (não por componente) porque ainda não existe componente não-linear real pra calibrar
// algo mais fino — ver .spec/archive/legacy-v2/lasecsimul.spec, seção 7.4.
constexpr uint32_t kMaxNonlinearIterations = 50;

// Ver SimulationSession::McuPositionTracking (.hpp) -- precisa ficar bem maior que a folga do
// Scheduler (5-20ms) pra nunca excluir por engano um MCU genuinamente lento mas ainda progredindo.
// Ponto de partida a refinar com medição real, não considerado definitivo.
constexpr auto kStaleMcuTimeout = std::chrono::milliseconds(1000);
constexpr size_t kMaxComponentStateBytes = 16u * 1024u * 1024u;

// F9.5: unico typeId de instancia de PLC nesta rodada -- sem paleta/editor grafico ainda (ver plano
// F9), entao nao ha por que ter N "tipos" distintos como MCU (N chips diferentes); o que varia por
// instancia e' o artefato carregado via SimulationSession::loadPlcArtifact(), nao o typeId.
constexpr const char* kPlcInstanceTypeId = "plc.instance";

// Cadência máxima de postStep() por componente dinâmico (ver
// SimulationSession::advanceDynamicComponentsUnlocked). 16'666'667ns = mesma constante de 60Hz que
// simulide-complex/src/lib.c já usa internamente para o tick de rolagem de OLED/servo -- não é um
// valor novo escolhido a dedo, é a granularidade que o único consumidor real já assume.
constexpr uint64_t kDynamicComponentTickNs = 16'666'667ull;

std::vector<uint8_t> readComponentStateWithGrowth(
    IComponentModel& component,
    size_t initialCapacity,
    bool telemetry) {
    std::vector<uint8_t> buffer(initialCapacity);
    const auto read = [&](uint8_t* out, size_t cap) {
        return telemetry ? component.getTelemetryState(out, cap) : component.getState(out, cap);
    };
    size_t written = read(buffer.data(), buffer.size());
    if (written > buffer.size()) {
        if (written > kMaxComponentStateBytes)
            throw std::runtime_error("estado de componente excede limite de 16 MiB");
        buffer.resize(written);
        written = read(buffer.data(), buffer.size());
        if (written > buffer.size())
            throw std::runtime_error("estado de componente mudou de tamanho durante a leitura");
    }
    buffer.resize(written);
    return buffer;
}

std::optional<std::string> validationError(const char* code, std::string message) {
    return std::string(code) + "|" + std::move(message);
}

bool propertyKindMatches(const PropertyValue& value, PropertyValueKind expectedKind) {
    switch (expectedKind) {
        case PropertyValueKind::Number: return std::holds_alternative<double>(value);
        case PropertyValueKind::String: return std::holds_alternative<std::string>(value);
        case PropertyValueKind::Bool: return std::holds_alternative<bool>(value);
        case PropertyValueKind::Point: return std::holds_alternative<PropertyPoint>(value);
    }
    return false;
}

// Bit alto reservado para distinguir um `subcircuitInstanceId` de um `componentIndex` comum no
// mesmo espaço numérico de `instanceId` na fronteira IPC (ambos uint32_t) -- "id sintético" que a
// spec explicitamente deixa como decisão de implementação (.spec/archive/legacy-v2/lasecsimul-subcircuits.spec,
// seção 5.1, item 2). Um subcircuito nunca tem `componentIndex` próprio (orquestra filhos reais),
// então não há colisão de espaço de id real a evitar, só de REPRESENTAÇÃO na mesma variável.
constexpr uint32_t kSubcircuitInstanceFlag = 0x8000'0000u;

registry::ComponentParams paramsFromPropertiesJson(const std::string& propertiesJson) {
    registry::ComponentParams params;
    nlohmann::json props;
    try {
        props = nlohmann::json::parse(propertiesJson.empty() ? "{}" : propertiesJson);
    } catch (const std::exception&) {
        return params;
    }
    if (!props.is_object()) return params;
    for (const auto& [key, value] : props.items()) {
        if (value.is_boolean()) params.properties[key] = value.get<bool>();
        else if (value.is_string()) params.properties[key] = value.get<std::string>();
        else if (value.is_number()) params.properties[key] = value.get<double>();
        // Array preservado como o PRÓPRIO texto JSON (`PropertyValue` só guarda escalar, ver
        // `ComponentParams`): é o que permite `control.sum`/`control.calc_expression` receberem a
        // lista `inputs` do `.lssubcircuit` sem inventar uma segunda serialização (ver
        // `components::SignalMathBlock::declaredInputIds`). Descartá-la aqui fazia todo bloco de N
        // entradas cair no par default `in0`/`in1` e desalinhar dos fios internos autorados.
        else if (value.is_array()) params.properties[key] = value.dump();
        // "point" (objeto {x,y}) omitido nesta primeira versão -- nenhum componente built-in tem
        // propriedade desse tipo alimentada por subcircuito ainda.
    }
    return params;
}

std::string tunnelNameFromPropertiesJson(const std::string& propertiesJson) {
    try {
        const nlohmann::json props = nlohmann::json::parse(propertiesJson.empty() ? "{}" : propertiesJson);
        return props.value("name", std::string{});
    } catch (const std::exception&) {
        return {};
    }
}
} // namespace

std::optional<SimulationSession::UartRxSnapshot>
SimulationSession::tryDrainUartRx(uint32_t component) const {
    return m_scheduler.trySynchronized([&]() -> UartRxSnapshot {
        UartRxSnapshot snapshot;
        if (const auto dropped = propertyValueOfUnlocked(component, "uart_rx_dropped");
            dropped && std::holds_alternative<double>(*dropped)) {
            snapshot.dropped = std::get<double>(*dropped);
        }

        // Quando o RX do instrumento esta' no mesmo no' de um pino TX dedicado de uma MCU,
        // prefira a copia byte-exata independente publicada pelo modulo USART. O fio continua
        // eletricamente presente e sendo simulado; so' a observacao de texto do instrumento deixa
        // de depender do alinhamento entre a thread QEMU e a amostragem bit-a-bit do plugin.
        if (component < m_componentInstances.size() && m_componentInstances[component]) {
            const auto& slots = m_netlist.pinSlotsOf(component);
            auto rxIt = slots.find("rx");
            if (rxIt == slots.end()) rxIt = slots.find("RX");
            if (rxIt != slots.end() && rxIt->second < m_topology.slotToNode.size()) {
                const uint32_t node = m_topology.slotToNode[rxIt->second];
                if (node < m_topology.pinRefsByNode.size()) {
                    for (const simulation::NodePinRef& ref : m_topology.pinRefsByNode[node]) {
                        if (ref.componentIndex == component ||
                            ref.componentIndex >= m_componentInstances.size()) {
                            continue;
                        }
                        auto* source = dynamic_cast<mcu::McuComponent*>(
                            m_componentInstances[ref.componentIndex].get());
                        if (!source) continue;
                        bool sourceBusy = false;
                        const std::optional<std::string> tapped =
                            source->tryDrainUartTxWireTap(ref.localPinIndex, component, sourceBusy);
                        if (sourceBusy) {
                            // Nao drene o receptor eletrico: nenhum byte foi obtido do tap e o
                            // proximo poll deve repetir a tentativa integralmente.
                            snapshot.dataHex.clear();
                            snapshot.pending = 0.0;
                            return snapshot;
                        }
                        if (!tapped) continue;

                        // Esvazia a copia eletrica do receptor para ela nao crescer/estourar. Seu
                        // conteudo pode conter bytes corrompidos e nunca e' misturado com o tap.
                        (void)propertyValueOfUnlocked(component, "uart_rx_hex");
                        snapshot.dataHex = *tapped;
                        snapshot.pending = 0.0;
                        return snapshot;
                    }
                }
            }
        }

        const auto data = propertyValueOfUnlocked(component, "uart_rx_hex");
        if (!data || !std::holds_alternative<std::string>(*data)) {
            throw std::runtime_error("componente nao implementa canal UART");
        }
        snapshot.dataHex = std::get<std::string>(*data);
        if (const auto pending = propertyValueOfUnlocked(component, "uart_rx_pending");
            pending && std::holds_alternative<double>(*pending)) {
            snapshot.pending = std::get<double>(*pending);
        }
        return snapshot;
    });
}

SimulationSession::SimulationSession(plugins::GlobalPluginCache& globalCache, size_t componentCapacity,
                                     resources::ResourceGovernor resourceGovernor)
    : m_globalCache(globalCache), m_resourceGovernor(std::move(resourceGovernor)),
      m_pluginRuntime(globalCache), m_mnaSolver(m_resourceGovernor),
      m_scheduler(componentCapacity, [this] { return settleStep(); }),
      m_flowControlInput(m_scheduler.registerInputProducer(simulation::InputDomain::Kind::FlowControl)),
      m_pythonRuntime(m_resourceGovernor.budget()),
      m_instrumentCaptures(m_resourceGovernor.budget().scopeHistoryBytes),
      m_commandQueue(m_resourceGovernor.budget().commandQueueCapacity,
          m_scheduler.registerInputProducer(simulation::InputDomain::Kind::Commands),m_scheduler.acceptedAccessView()) {
    m_scheduler.setBeforeExecutionCallback([this] {
        beginExecutionIfNeeded();
        if (!publishSimulationPlan()) {
            throw std::logic_error("SimulationPlan so pode ser publicado com a simulacao parada");
        }
        // stopSimulation() limpa a fila de eventos do Scheduler, embora o SimulationPlan possa
        // continuar válido. Rearmar aqui garante que um novo start agenda novamente as tasks PLC.
        schedulePlcScansUnlocked(m_runtimeState.virtualTimeNs);
        schedulePythonScansUnlocked(m_runtimeState.virtualTimeNs);
        scheduleNativeSamplingUnlocked(true);
        // A retained signal plan survives Stop, but its runtime was reset. With no
        // electrical dirty work, the first accepted step otherwise skips t=0.
        if (m_runtimeState.virtualTimeNs == 0 && m_runtimeState.signals.graph())
            m_scheduler.scheduleAt(0, [] {}, simulation::LockstepSync::Hard);
        (void)m_commandQueue.acceptEmpty(m_scheduler.nowNs());
    });
    m_scheduler.setTimeStepCallbacks(
        [this](uint64_t previous, uint64_t current) {
            const TransientStepContext context{current, current - previous, m_transientSettings.method,
                                               m_acceptedTransientSteps.load(std::memory_order_relaxed)};
            // Política cross-domain explícita: atuadores consomem o último sinal ACEITO; sensores
            // só publicarão a solução elétrica atual em onStableStepUnlocked(). Isso introduz uma
            // fronteira causal de um passo aceito e impede loop algébrico interdomínio incidental.
            applySignalActuatorsUnlocked();
            sampleElectricalBridgeActuatorsFromSignalUnlocked();
            m_runtimeState.signals.beginContinuousStep(previous, current);
            for (uint32_t i : m_reactiveComponentIndices) {
                IComponentModel* component = m_componentInstances[i].get();
                component->beginTransientStep(context);
                m_scheduler.dirtySet().insert(i);
            }
        },
        [this](uint64_t previous, uint64_t current, bool eventBoundary) -> simulation::Scheduler::TimeStepDecision {
            double maximumError = 0.0;
            const double signalError = m_runtimeState.signals.continuousErrorRatio(
                m_transientSettings.absoluteTolerance, m_transientSettings.relativeTolerance);
            if (m_transientSettings.adaptiveTimeStep && !eventBoundary) {
                maximumError = signalError;
                for (uint32_t index : m_reactiveComponentIndices) {
                    IComponentModel* component = m_componentInstances[index].get();
                    maximumError = std::max(maximumError, component->transientErrorRatio(
                        m_transientSettings.absoluteTolerance, m_transientSettings.relativeTolerance));
                }
            }
            if (!m_scheduler.lastSettleConvergedUnlocked()) maximumError = std::max(maximumError, 2.0);
            const bool atMinimumStep = current - previous <= m_transientSettings.minimumStepNs;
            const bool accept = eventBoundary || atMinimumStep || !m_transientSettings.adaptiveTimeStep || maximumError <= 1.0;
            for (uint32_t index : m_reactiveComponentIndices) {
                IComponentModel* component = m_componentInstances[index].get();
                if (accept) component->commitTransientStep();
                else component->rollbackTransientStep();
            }
            if (accept) ++m_acceptedTransientSteps;
            else ++m_rejectedTransientSteps;
            // FPGA (GHDL) só avança quando `current` é o tempo REALMENTE aceito -- nunca no
            // primeiro callback (TimeStepBeginFn), que roda ANTES de o passo adaptativo decidir
            // aceitar/rejeitar. GHDL não tem como "desfazer" um ADVANCE_TO (seu relógio interno é
            // monotônico), então avançá-lo num passo que depois é rejeitado/reencolhido
            // dessincronizaria o GHDL do timeline real do Scheduler pra sempre -- mesma razão pela
            // qual componentes reativos só fazem commitTransientStep() aqui, não no callback de
            // início. Ver plano FPGA, ".claude/plans/golden-puzzling-quasar.md": "o Core continua
            // sendo a autoridade do tempo".
            if (accept) {
                // Antes de qualquer instrumento gravar o instante aceito: as bordas que já passaram pelo fio.
                for (uint32_t i : m_mcuComponentIndices)
                    static_cast<mcu::McuComponent*>(m_componentInstances[i].get())
                        ->advanceWires(current, mcu::WireMoment::AcceptedStep);
                m_scheduler.dirtySet().reserveAdditional(m_acceptedStepParticipants.size());
                simulation::executeAcceptedStepParticipants(m_acceptedStepParticipants,
                    [](const auto& entry) { return entry.second; }, previous, current);
            }
            if (accept) advanceDynamicComponentsUnlocked(current - previous);
            if (accept) m_runtimeState.signals.commitContinuousStep();
            else m_runtimeState.signals.rollbackContinuousStep();
            const bool integrating = !m_reactiveComponentIndices.empty() || m_runtimeState.signals.hasContinuousStates();
            if (accept)
                for (uint32_t i : m_mcuComponentIndices) {
                    auto* mcu = static_cast<mcu::McuComponent*>(m_componentInstances[i].get());
                    if (integrating) mcu->noteAnalogStep(previous, current, !eventBoundary);
                    else mcu->noteAnalogStep(0, 0, true);
                }
            return {accept, maximumError, integrating};
        });
    m_scheduler.setStableStepCallback([this](uint64_t timestampNs) { onStableStepUnlocked(timestampNs); });
    m_scheduler.setAcceptedInputsCallback([this](uint64_t timestampNs) {
        for(uint32_t index:m_mcuComponentIndices)
            static_cast<mcu::McuComponent*>(m_componentInstances[index].get())->acceptCheckedInputs(timestampNs);
    });
    m_scheduler.setSpeculationInputsCallback([this](uint64_t timestampNs){
        for(uint32_t index:m_mcuComponentIndices)
            static_cast<mcu::McuComponent*>(m_componentInstances[index].get())->publishCheckedInputWindow(timestampNs);
        (void)m_flowControlInput.invalidate();
        if(m_signalRecorder.flowControlUnconditionallyReady())
            (void)m_flowControlInput.publishUnchangedSince(timestampNs,UINT64_MAX);
    });
    m_seriesResolver = [this](const simulation::SeriesChannelRequest& channel) -> std::optional<simulation::SignalSlotHandle> {
        try {
            return m_runtimeState.signals.output(signalPortBlockId(channel.componentIndex, channel.port));
        } catch (const std::exception&) {
            return std::nullopt; // porta fora do plano em execução: coluna NaN, `resolved` = 0
        }
    };
    m_scheduler.setRestCallback([this] { publishSnapshot(); });
    m_scheduler.setCommandDrainCallback([this] { drainCommandQueue(); });
    m_scheduler.setCommandPendingCallback([this] { return m_commandQueue.hasPending(); });
    m_scheduler.setAdvanceLimitCallback([this] { return computeSlowestMcuPositionNs(); });
    m_scheduler.setExactAdvanceLimitCallback([this] { return computeLockstepMcuLimitNs(); });
    m_scheduler.setFlowControlCallback([this] { return m_signalRecorder.readyToAdvance(); });
    m_scheduler.setConsumerAdvanceLimitCallback([this] {
        return m_instrumentCaptures.advanceLimit(m_scheduler.nowNsUnlocked(),m_runtimeState.virtualTimeNs,
            m_instrumentCaptures.hasActive()?instrumentIssuedUntilNs():0);
    });
    const auto mcuAt = [this](uint32_t i) { return static_cast<mcu::McuComponent*>(m_componentInstances[i].get()); };
    m_scheduler.setArtifactPort({
        [this, mcuAt] { for (uint32_t i : m_mcuComponentIndices) mcuAt(i)->serviceArtifact(); },
        [this, mcuAt] {
            return std::any_of(m_mcuComponentIndices.begin(), m_mcuComponentIndices.end(),
                               [&](uint32_t i) { return mcuAt(i)->artifactHasNews(); });
        },
        [this, mcuAt](bool awake) { for (uint32_t i : m_mcuComponentIndices) mcuAt(i)->watchArtifact(awake); },
        [this, mcuAt] {
            return std::any_of(m_mcuComponentIndices.begin(), m_mcuComponentIndices.end(),
                               [&](uint32_t i) { return mcuAt(i)->i2cEarly(); });
        },
        [this, mcuAt] {
            bool ran = false;
            for (uint32_t i : m_mcuComponentIndices) ran = mcuAt(i)->driveArtifact() || ran;
            return ran;
        },
    });
    m_scheduler.setTimeSettledCallback([this](uint64_t nowNs, uint64_t nextEventNs, uint64_t nextHardEventNs) {
        // Com mais de um MCU em lockstep, uma escrita de um pode mudar uma entrada de outro que o circuito liga a ele
        // no mesmo instante: cada guest só corre até onde os outros do seu grupo já provaram ter chegado (+ folga
        // mínima, ver McuComponent::publishLockstepTime). Sem ligação entre eles, cada um anda no seu ritmo: antes
        // todos esperavam por todos, e duas placas independentes sincronizavam a cada 20 us.
        if (m_mcuCouplingDirty) computeMcuCouplingUnlocked();
        const size_t count = m_mcuComponentIndices.size();
        m_lockstepLimitScratch.resize(count);
        bool hasLockstep = false;
        for (size_t k = 0; k < count; ++k) {
            // Fora de settle (inclusive um cortado pelo limite de iterações): a fila LEGACY que
            // esperava o settle da última mudança pode seguir.
            auto* mcu = static_cast<mcu::McuComponent*>(m_componentInstances[m_mcuComponentIndices[k]].get());
            mcu->onSettleFinished();
            m_lockstepLimitScratch[k] = mcu->lockstepLimitNs();
            hasLockstep = hasLockstep || m_lockstepLimitScratch[k].has_value();
        }
        if (!hasLockstep) return;
        const auto groupOf = [this](uint32_t component) {
            return component < m_mcuCouplingByComponent.size() ? m_mcuCouplingByComponent[component] : 0u;
        };
        // Um mesmo relógio real para todos: cada QEMU ajusta o próprio ritmo de instrução a ele.
        const std::optional<uint64_t> scheduleNs = m_scheduler.realTimeScheduleNs();
        for (size_t k = 0; k < count; ++k) {
            const uint32_t group = groupOf(m_mcuComponentIndices[k]);
            uint64_t peersNs = UINT64_MAX;
            for (size_t j = 0; j < count; ++j)
                if (j != k && m_lockstepLimitScratch[j] && groupOf(m_mcuComponentIndices[j]) == group)
                    peersNs = std::min(peersNs, *m_lockstepLimitScratch[j]);
            static_cast<mcu::McuComponent*>(m_componentInstances[m_mcuComponentIndices[k]].get())
                ->publishLockstepTime(nowNs, nextEventNs, nextHardEventNs, peersNs, scheduleNs,
                                      m_scheduler.consumerAdvanceLimitNs());
        }
        // Um guest parado esperando o Core num instante que o Core ainda não alcança (outro MCU não o provou): os
        // que estão atrás avisam ao passar dele, sem parar. Antes cada um dizia onde estava só nas próprias
        // sincronizações, e duas placas que liam I2C em laço andavam alternadas (~0,1x do tempo real).
        // O tempo que cada um passa assim vai ao QEMU dele (addLockstepPeerWait): não é custo fixo para o
        // esticamento de tempo real, os outros recuperam o atraso esticando o deles.
        if (count < 2) return;
        m_lockstepWaitScratch.resize(count);
        m_lockstepPeerWaitSince.resize(count, 0);
        uint64_t wantedNs = UINT64_MAX;
        for (size_t k = 0; k < count; ++k) {
            const auto* mcu = static_cast<const mcu::McuComponent*>(m_componentInstances[m_mcuComponentIndices[k]].get());
            const std::optional<uint64_t> waitNs = mcu->lockstepWaitNs();
            m_lockstepWaitScratch[k] = waitNs && *waitNs > nowNs ? *waitNs : 0;
            if (m_lockstepWaitScratch[k]) wantedNs = std::min(wantedNs, m_lockstepWaitScratch[k]);
        }
        const uint64_t hostNowNs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
        for (size_t k = 0; k < count; ++k) {
            auto* mcu = static_cast<mcu::McuComponent*>(m_componentInstances[m_mcuComponentIndices[k]].get());
            if (m_lockstepPeerWaitSince[k] && hostNowNs > m_lockstepPeerWaitSince[k])
                mcu->addLockstepPeerWait(hostNowNs - m_lockstepPeerWaitSince[k]);
            const uint64_t waitNs = m_lockstepWaitScratch[k];
            const bool onPeers = waitNs && std::any_of(m_lockstepLimitScratch.begin(), m_lockstepLimitScratch.end(),
                                                       [&](const std::optional<uint64_t>& limit) { return limit && *limit < waitNs; });
            m_lockstepPeerWaitSince[k] = onPeers ? hostNowNs : 0;
        }
        if (wantedNs == UINT64_MAX) return;
        for (size_t k = 0; k < count; ++k)
            if (m_lockstepLimitScratch[k] && *m_lockstepLimitScratch[k] < wantedNs)
                static_cast<mcu::McuComponent*>(m_componentInstances[m_mcuComponentIndices[k]].get())
                    ->requestLockstepReport(wantedNs);
    });
    setTransientSettings(m_transientSettings);
}

void SimulationSession::invalidatePlan(simulation::PlanDomain domains) {
    if (domains == simulation::PlanDomain::None) return;
    if ((domains & simulation::PlanDomain::Electrical) != simulation::PlanDomain::None &&
        (!m_signalSubscribers.empty() || !m_pauseConditions.empty())) {
        domains = domains | simulation::PlanDomain::Signal;
    }
    if ((domains & simulation::PlanDomain::Signal) != simulation::PlanDomain::None) {
        m_signalRoutesDirty = true;
    }
    std::lock_guard<std::mutex> lock(m_planMutex);
    ++m_authoringRevision;
    if ((domains & simulation::PlanDomain::Electrical) != simulation::PlanDomain::None) {
        ++m_electricalPlanRevision;
    }
    m_planInvalidation.invalidate(domains);
}

simulation::PlanDomain SimulationSession::refreshComponentExecutionLists(uint32_t componentIndex) {
    IComponentModel* component = componentIndex < m_componentInstances.size()
                                     ? m_componentInstances[componentIndex].get()
                                     : nullptr;
    const auto setMembership = [componentIndex](std::vector<uint32_t>& list, bool member) {
        const auto position = std::lower_bound(list.begin(), list.end(), componentIndex);
        const bool present = position != list.end() && *position == componentIndex;
        if (member == present) return false;
        if (member) list.insert(position, componentIndex);
        else list.erase(position);
        return true;
    };

    simulation::PlanDomain changed = simulation::PlanDomain::None;
    const bool activeChanged = setMembership(m_activeComponentIndices, component != nullptr);
    // The bridge cache depends on active membership (a component's type is fixed per instance);
    // setProperty() also lands here on every slider move, which must not rebuild it.
    if (activeChanged) ++m_bridgeTopologyRevision;
    const bool reactiveChanged = setMembership(m_reactiveComponentIndices, component && component->isReactive());
    const bool nonlinearChanged = setMembership(m_nonlinearComponentIndices, component && component->isNonlinear());
    if (activeChanged || reactiveChanged || nonlinearChanged) {
        changed = changed | simulation::PlanDomain::ExecutionIndex;
    }
    const bool isFpga = component && dynamic_cast<fpga::FpgaComponent*>(component) != nullptr;
    auto* acceptedStepParticipant = component
                                        ? dynamic_cast<simulation::AcceptedStepParticipant*>(component)
                                        : nullptr;
    auto acceptedParticipant = std::lower_bound(
        m_acceptedStepParticipants.begin(), m_acceptedStepParticipants.end(), componentIndex,
        [](const auto& entry, uint32_t index) { return entry.first < index; });
    const bool hadAcceptedParticipant = acceptedParticipant != m_acceptedStepParticipants.end() &&
                                        acceptedParticipant->first == componentIndex;
    bool acceptedParticipantChanged = false;
    if (acceptedStepParticipant && !hadAcceptedParticipant) {
        m_acceptedStepParticipants.insert(acceptedParticipant, {componentIndex, acceptedStepParticipant});
        acceptedParticipantChanged = true;
    } else if (!acceptedStepParticipant && hadAcceptedParticipant) {
        m_acceptedStepParticipants.erase(acceptedParticipant);
        acceptedParticipantChanged = true;
    } else if (acceptedStepParticipant && hadAcceptedParticipant &&
               acceptedParticipant->second != acceptedStepParticipant) {
        acceptedParticipant->second = acceptedStepParticipant;
        acceptedParticipantChanged = true;
    }
    const bool isMcu = component && dynamic_cast<mcu::McuComponent*>(component) != nullptr;
    const bool fpgaChanged = setMembership(m_fpgaComponentIndices, isFpga);
    const bool mcuChanged = setMembership(m_mcuComponentIndices, isMcu);
    if (fpgaChanged || mcuChanged) {
        changed = changed | simulation::PlanDomain::ExecutionIndex | simulation::PlanDomain::External;
    }
    if (acceptedParticipantChanged)
        changed = changed | simulation::PlanDomain::ExecutionIndex | simulation::PlanDomain::External;
    const bool isPlc = component && dynamic_cast<plc::PlcComponent*>(component) != nullptr;
    if (setMembership(m_plcComponentIndices, isPlc)) {
        changed = changed | simulation::PlanDomain::ExecutionIndex | simulation::PlanDomain::Plc;
    }
    const bool isPython = component && dynamic_cast<python::PythonProgramBlock*>(component) != nullptr;
    if (setMembership(m_pythonComponentIndices, isPython)) {
        changed = changed | simulation::PlanDomain::ExecutionIndex | simulation::PlanDomain::Python | simulation::PlanDomain::Signal;
        m_pythonScanScheduledNs.clear();
        m_pythonDuePeriods.clear();
    }
    if (setMembership(m_signalSubscribers, component && !component->signalSubscriptions().empty())) {
        changed = changed | simulation::PlanDomain::ExecutionIndex | simulation::PlanDomain::Signal;
    }
    const bool isOscilloscope=component && dynamic_cast<components::Oscope*>(component)!=nullptr;
    setMembership(m_oscilloscopeIndices,isOscilloscope);
    setMembership(m_audioOutIndices,component && dynamic_cast<components::AudioOut*>(component)!=nullptr);
    setMembership(m_logicAnalyzerIndices,component && dynamic_cast<components::LogicAnalyzer*>(component)!=nullptr);
    if (setMembership(m_dynamicComponentIndices, component && component->isDynamic() && !isOscilloscope)) {
        // Sai ou entra na lista: zera o acumulado em vez de deixar (index reciclado por uma
        // instância nova herdaria ns acumulados de quem ocupava este índice antes).
        m_dynamicAccumulatedNs.erase(componentIndex);
        changed = changed | simulation::PlanDomain::ExecutionIndex;
    }
    scheduleNativeSamplingUnlocked();
    return changed;
}

bool SimulationSession::publishSimulationPlan() {
    if (m_scheduler.isRunning()) return false;
    simulation::PlanCompileInput input;
    {
        std::lock_guard<std::mutex> lock(m_planMutex);
        if (m_planInvalidation.empty() && m_publishedPlan) return true;
        input.authoringRevision = m_authoringRevision;
        input.electricalRevision = m_electricalPlanRevision;
        input.invalidation = m_planInvalidation;
        input.previous = m_publishedPlan;
    }

    rebuildTopologyIfNeeded();
    rebuildSignalRoutesIfNeeded();
    refreshMcuObserversIfNeeded();
    input.componentCapacity = m_componentInstances.size();
    input.normalizedComponentState.resize(m_componentInstances.size());
    for (uint32_t componentIndex : m_activeComponentIndices) {
        IComponentModel* component = m_componentInstances[componentIndex].get();
        nlohmann::json normalized{{"typeId", component->typeId()}, {"pins", nlohmann::json::array()},
                                  {"properties", nlohmann::json::object()}};
        for (const Pin& pin : component->pins()) normalized["pins"].push_back(pin.id);
        for (PropertyDescriptor& descriptor : component->propertyDescriptors()) {
            normalized["properties"][descriptor.name] = std::visit([](const auto& value) -> nlohmann::json {
                using Value = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<Value, PropertyPoint>) {
                    return nlohmann::json{{"x", value.x}, {"y", value.y}};
                } else {
                    return nlohmann::json(value);
                }
            }, descriptor.get());
        }
        input.normalizedComponentState[componentIndex] = normalized.dump();
    }
    input.electricalTopology = &m_topology;
    input.execution = m_runtimeState.execution;
    input.resolvedSignalSubscribers = m_runtimeState.resolvedSignalSubscribers;
    simulation::SignalGraphDefinition materializedSignalGraph =
        materializeSignalGraphUnlocked(m_signalGraphDefinition);
    input.signalGraph = &materializedSignalGraph;
    input.electricalSignalBridges = m_electricalSignalBridgeDefinitions;
    std::vector<python::PythonBlockDefinition> configuredPythonBlocks = m_pythonBlockDefinitions;
    for (const uint32_t componentIndex : m_pythonComponentIndices) {
        const auto* block = static_cast<const python::PythonProgramBlock*>(m_componentInstances[componentIndex].get());
        if (!block || block->source().empty()) continue;
        python::PythonBlockDefinition definition;
        definition.blockId = std::to_string(componentIndex);
        definition.source = block->source();
        definition.rateGroupId = "schematic-period-" + std::to_string(block->periodNs());
        const auto typeName = [](python::PythonPortType type) -> std::string {
            return type == python::PythonPortType::Bool ? "bool"
                 : type == python::PythonPortType::Int64 ? "int64" : "real";
        };
        for (const auto& port : block->inputs()) definition.inputs.push_back({port.name, typeName(port.type), port.initialValue});
        for (const auto& port : block->outputs()) definition.outputs.push_back({port.name, typeName(port.type), port.initialValue});
        configuredPythonBlocks.push_back(std::move(definition));
    }
    m_pythonRuntime.configure(configuredPythonBlocks);
    input.pythonBlocks.reserve(configuredPythonBlocks.size());
    for (const auto& block : configuredPythonBlocks) {
        input.pythonBlocks.push_back({block.blockId, block.source, block.rateGroupId, block.dependencies});
    }
    input.plcInstances.reserve(m_plcComponentIndices.size());
    for (uint32_t componentIndex : m_plcComponentIndices) {
        auto* plcComponent = static_cast<plc::PlcComponent*>(m_componentInstances[componentIndex].get());
        simulation::PlcInstanceDescriptor descriptor;
        descriptor.componentIndex = componentIndex;
        if (plcComponent->artifact()) {
            descriptor.artifact = std::make_shared<const plc::PlcNativeModule>(*plcComponent->artifact());
        }
        descriptor.taskIntervalNs = plcComponent->taskIntervalNs();
        descriptor.ioBindingRequests = plcComponent->ioBindingRequests();
        input.plcInstances.push_back(std::move(descriptor));
    }

    // Staging: nenhuma referência publicada muda antes de compile() concluir integralmente.
    std::shared_ptr<const simulation::SimulationPlan> staged = simulation::PlanCompiler::compile(input);
    m_runtimeState.bind(staged);
    ++m_bridgeTopologyRevision; // a new plan may re-number or re-list components
    // The first sample of the new plan already sees the HART devices' Output variables (configuration
    // and the values saved with the project, e.g. a positioner's calibration), not a zero.
    publishHartOutputsToSignalUnlocked();
    m_runtimeState.signals.executeUntil(m_runtimeState.virtualTimeNs);
    if (const std::optional<uint64_t> next = m_runtimeState.signals.nextEventNs();
        next && *next > m_runtimeState.virtualTimeNs &&
        (!m_signalBoundaryScheduledNs || *next < *m_signalBoundaryScheduledNs)) {
        m_signalBoundaryScheduledNs = *next;
        const uint64_t generation = m_signalScheduleGeneration;
        m_scheduler.scheduleAt(*next, [this, boundary = *next, generation] {
            if (generation != m_signalScheduleGeneration || m_signalBoundaryScheduledNs != boundary) return;
            m_signalBoundaryScheduledNs.reset();
            m_runtimeState.signals.noteExplicitBoundary(boundary);
        });
    }
    schedulePlcScansUnlocked(m_runtimeState.virtualTimeNs);
    schedulePythonScansUnlocked(m_runtimeState.virtualTimeNs);
    {
        std::lock_guard<std::mutex> lock(m_planMutex);
        m_publishedPlan = std::move(staged);
        m_planInvalidation.clear(input.invalidation.domains());
    }
    return true;
}

void SimulationSession::setSignalGraph(simulation::SignalGraphDefinition definition) {
    runViaCommandQueue([definition = std::move(definition)](SimulationSession& self) mutable {
        if (self.m_scheduler.isRunning()) {
            throw std::runtime_error("setSignalGraph requer simulacao parada para publicar SignalPlan");
        }
        // Compile the effective graph before mutating authoring state so a malformed
        // graph or a HART port collision is transactionally rejected.
        (void)simulation::SignalCompiler::compile(self.materializeSignalGraphUnlocked(definition));
        self.m_signalGraphDefinition = std::move(definition);
        self.m_signalBoundaryScheduledNs.reset();
        ++self.m_signalScheduleGeneration;
        self.invalidatePlan(simulation::PlanDomain::Signal);
    });
}

void SimulationSession::setElectricalSignalBridges(
    std::vector<simulation::ElectricalSignalBridgeDefinition> definitions) {
    runViaCommandQueue([definitions = std::move(definitions)](SimulationSession& self) mutable {
        if (self.m_scheduler.isRunning())
            throw std::runtime_error("setElectricalSignalBridges requer simulacao parada");
        const auto engine = simulation::SignalCompiler::compile(self.m_signalGraphDefinition);
        std::unordered_set<uint32_t> components;
        std::unordered_set<std::string> sensorTargets;
        for (const auto& bridge : definitions) {
            if (bridge.componentIndex >= self.m_componentInstances.size() ||
                !self.m_componentInstances[bridge.componentIndex])
                throw std::invalid_argument("bridge referencia componente inexistente");
            if (!components.insert(bridge.componentIndex).second)
                throw std::invalid_argument("componente possui mais de um bridge");
            const char* expectedType = nullptr;
            bool sensor = false;
            switch (bridge.kind) {
            case simulation::ElectricalSignalBridgeKind::VoltageSensor:
                expectedType = "bridges.voltage_sensor"; sensor = true; break;
            case simulation::ElectricalSignalBridgeKind::CurrentSensor:
                expectedType = "bridges.current_sensor"; sensor = true; break;
            case simulation::ElectricalSignalBridgeKind::DigitalInput:
                expectedType = "bridges.digital_input"; sensor = true; break;
            case simulation::ElectricalSignalBridgeKind::ControlledVoltageSource:
                expectedType = "bridges.controlled_voltage_source"; break;
            case simulation::ElectricalSignalBridgeKind::ControlledCurrentSource:
                expectedType = "bridges.controlled_current_source"; break;
            case simulation::ElectricalSignalBridgeKind::DigitalOutput:
                expectedType = "bridges.digital_output"; break;
            }
            if (std::string_view(self.m_componentInstances[bridge.componentIndex]->typeId()) != expectedType)
                throw std::invalid_argument("kind do bridge nao corresponde ao componente eletrico");
            const simulation::SignalPortDefinition output =
                simulation::SignalCompiler::outputDefinition(engine, bridge.signalBlockId);
            const bool digital = bridge.kind == simulation::ElectricalSignalBridgeKind::DigitalInput ||
                                 bridge.kind == simulation::ElectricalSignalBridgeKind::DigitalOutput;
            const simulation::SignalScalarType expectedScalar = digital
                ? simulation::SignalScalarType::Bool : simulation::SignalScalarType::Real;
            std::string_view expectedUnit;
            if (bridge.kind == simulation::ElectricalSignalBridgeKind::VoltageSensor ||
                bridge.kind == simulation::ElectricalSignalBridgeKind::ControlledVoltageSource) expectedUnit = "V";
            else if (bridge.kind == simulation::ElectricalSignalBridgeKind::CurrentSensor ||
                     bridge.kind == simulation::ElectricalSignalBridgeKind::ControlledCurrentSource) expectedUnit = "A";
            if (output.type.scalar != expectedScalar || output.type.width != 1 || output.unit != expectedUnit)
                throw std::invalid_argument("tipo/largura/unidade incompativel no bridge: " + bridge.signalBlockId);
            if (sensor) {
                if (!simulation::SignalCompiler::isExternalInput(engine, bridge.signalBlockId))
                    throw std::invalid_argument("sensor bridge exige ExternalInput");
                if (!sensorTargets.insert(bridge.signalBlockId).second)
                    throw std::invalid_argument("mais de um sensor publica no mesmo ExternalInput");
            }
        }
        self.m_electricalSignalBridgeDefinitions = std::move(definitions);
        self.invalidatePlan(simulation::PlanDomain::Signal);
    });
}

void SimulationSession::setPythonBlocks(std::vector<python::PythonBlockDefinition> definitions) {
    runViaCommandQueue([definitions = std::move(definitions)](SimulationSession& self) mutable {
        if (self.m_scheduler.isRunning())
            throw std::runtime_error("setPythonBlocks requer simulacao parada para publicar PythonPlan");
        // PythonRuntime::configure validates IDs and payload before mutating the session plan.
        self.m_pythonRuntime.configure(definitions);
        self.m_pythonBlockDefinitions = std::move(definitions);
        self.m_pythonBlockFaultReported.clear();
        self.invalidatePlan(simulation::PlanDomain::Python);
    });
}

std::vector<python::PythonStepResult> SimulationSession::stepPythonBatch(
    const std::string& rateGroupId, const std::vector<python::PythonStep>& steps) {
    return runViaCommandQueue([rateGroupId, steps](SimulationSession& self) {
        if (!self.publishSimulationPlan() && !self.m_scheduler.isRunning())
            throw std::runtime_error("falha ao publicar PythonPlan");
        std::shared_ptr<const simulation::SimulationPlan> plan;
        {
            std::lock_guard<std::mutex> lock(self.m_planMutex);
            plan = self.m_publishedPlan;
        }
        if (!plan || !plan->python) throw std::runtime_error("PythonPlan nao publicado");
        std::vector<std::string> expected;
        for (const auto& block : plan->python->blocks) {
            if (block.rateGroupId == rateGroupId) expected.push_back(block.blockId);
        }
        if (expected.size() != steps.size())
            throw std::invalid_argument("STEP_BATCH deve conter exatamente o RateGroup publicado");
        for (size_t i = 0; i < expected.size(); ++i) {
            if (steps[i].blockId != expected[i])
                throw std::invalid_argument("STEP_BATCH fora da ordem deterministica do PythonPlan");
        }
        try {
            return self.m_pythonRuntime.stepBatch(self.m_scheduler.nowNs(), rateGroupId, steps);
        } catch (const std::exception& error) {
            if (self.m_pythonFaultCallback) {
                std::string detail = "RateGroup: " + rateGroupId + "; blocos Core: ";
                for (size_t i = 0; i < steps.size(); ++i) {
                    if (i) detail += ", ";
                    detail += steps[i].blockId;
                }
                detail += "\n";
                detail += error.what();
                try { self.m_pythonFaultCallback(self.m_scheduler.nowNs(), detail); } catch (...) { /* diagnóstico nunca pode derrubar o scheduler */ }
            }
            self.m_scheduler.pause();
            throw;
        } catch (...) {
            self.m_scheduler.pause();
            throw;
        }
    });
}

void SimulationSession::restartPythonRuntime() {
    runViaCommandQueue([](SimulationSession& self) { self.m_pythonRuntime.restart(); });
}

void SimulationSession::setPythonExecutable(std::string executable) {
    runViaCommandQueue([executable = std::move(executable)](SimulationSession& self) mutable {
        if (self.m_scheduler.isRunning())
            throw std::runtime_error("troca de interpretador Python exige simulação parada");
        self.m_pythonRuntime.setPythonExecutable(std::move(executable));
    });
}

void SimulationSession::setPythonStepTimeoutMs(uint32_t timeoutMs) {
    runViaCommandQueue([timeoutMs](SimulationSession& self) {
        self.m_pythonRuntime.setStepTimeoutMs(timeoutMs);
    });
}

void SimulationSession::loadPlcArtifact(uint32_t componentIndex, std::optional<plc::PlcNativeModule> module) {
    runViaCommandQueue([componentIndex, module = std::move(module)](SimulationSession& self) mutable {
        if (componentIndex >= self.m_componentInstances.size() || !self.m_componentInstances[componentIndex]) {
            throw std::invalid_argument("loadPlcArtifact: componente inexistente");
        }
        auto* plcComponent = dynamic_cast<plc::PlcComponent*>(self.m_componentInstances[componentIndex].get());
        if (!plcComponent) throw std::invalid_argument("loadPlcArtifact: componente nao e uma instancia de PLC");

        if (self.m_scheduler.isRunning()) {
            const auto& previous = plcComponent->artifact();
            if (!module || !previous || module->exportedIo.size() != previous->exportedIo.size()) {
                throw std::runtime_error("hot reload PLC exige interface de I/O idêntica; pare a simulação para alterar pinos");
            }
            for (size_t i = 0; i < module->exportedIo.size(); ++i) {
                const auto& nextIo = module->exportedIo[i];
                const auto& oldIo = previous->exportedIo[i];
                if (nextIo.ioId != oldIo.ioId || nextIo.name != oldIo.name || nextIo.direction != oldIo.direction || nextIo.iecType != oldIo.iecType) {
                    throw std::runtime_error("hot reload PLC exige interface de I/O idêntica; pare a simulação para alterar pinos");
                }
            }
            // runViaCommandQueue serializa esta troca com os scans no Scheduler. O módulo novo tem
            // exatamente os mesmos pinos, então o plano elétrico ativo continua válido.
            plcComponent->loadArtifact(std::move(module));
            return;
        }

        // Worker do artefato ANTERIOR (se houver) e' destruido dentro de loadArtifact() (troca
        // m_runtime); nenhum scan pode estar "no ar" pra esta instancia enquanto a simulacao esta
        // parada (pre-condicao ja checada acima), entao nao ha corrida com runPlcScanBatchUnlocked().
        plcComponent->loadArtifact(std::move(module));
        self.reregisterPinsIfChanged(componentIndex, plcComponent);
        self.m_plcScanScheduledNs.erase(componentIndex);
        ++self.m_plcScanGeneration[componentIndex];
        self.m_topologyDirty = true;
        self.m_topologyReuseSafe = false;
        self.invalidatePlan(simulation::PlanDomain::Electrical | simulation::PlanDomain::Plc);
        self.m_scheduler.dirtySet().insert(componentIndex);
    });
}

void SimulationSession::setPlcIoBindings(uint32_t componentIndex, std::vector<simulation::PlcIoBindingRequest> requests) {
    runViaCommandQueue([componentIndex, requests = std::move(requests)](SimulationSession& self) mutable {
        if (self.m_scheduler.isRunning()) {
            throw std::runtime_error("setPlcIoBindings requer simulacao parada para publicar SimulationPlan");
        }
        if (componentIndex >= self.m_componentInstances.size() || !self.m_componentInstances[componentIndex]) {
            throw std::invalid_argument("setPlcIoBindings: componente inexistente");
        }
        auto* plcComponent = dynamic_cast<plc::PlcComponent*>(self.m_componentInstances[componentIndex].get());
        if (!plcComponent) throw std::invalid_argument("setPlcIoBindings: componente nao e uma instancia de PLC");
        plcComponent->setIoBindingRequests(std::move(requests));
        // Resolucao/validacao real (tipo/ExternalInput/duplicatas) so acontece dentro de
        // PlanCompiler::compile() na proxima publishSimulationPlan() -- mesmo padrao de
        // setElectricalSignalBridges (que tambem valida via SignalCompiler::compile ali mesmo
        // e nao aqui, ainda que este caminho especifico nao precise recompilar o grafo).
        self.invalidatePlan(simulation::PlanDomain::Plc);
    });
}

void SimulationSession::setPlcTaskIntervalNs(uint32_t componentIndex, uint64_t intervalNs) {
    runViaCommandQueue([componentIndex, intervalNs](SimulationSession& self) {
        if (self.m_scheduler.isRunning()) {
            throw std::runtime_error("setPlcTaskIntervalNs requer simulacao parada para publicar SimulationPlan");
        }
        if (intervalNs == 0) throw std::invalid_argument("setPlcTaskIntervalNs: intervalo deve ser > 0");
        if (componentIndex >= self.m_componentInstances.size() || !self.m_componentInstances[componentIndex]) {
            throw std::invalid_argument("setPlcTaskIntervalNs: componente inexistente");
        }
        auto* plcComponent = dynamic_cast<plc::PlcComponent*>(self.m_componentInstances[componentIndex].get());
        if (!plcComponent) throw std::invalid_argument("setPlcTaskIntervalNs: componente nao e uma instancia de PLC");
        plcComponent->setTaskIntervalNs(intervalNs);
        self.invalidatePlan(simulation::PlanDomain::Plc);
    });
}

plc::PlcRuntime& SimulationSession::requirePlcRuntimeUnlocked(uint32_t componentIndex, const char* callerName) {
    if (componentIndex >= m_componentInstances.size() || !m_componentInstances[componentIndex]) {
        throw std::invalid_argument(std::string(callerName) + ": componente inexistente");
    }
    auto* plcComponent = dynamic_cast<plc::PlcComponent*>(m_componentInstances[componentIndex].get());
    if (!plcComponent) throw std::invalid_argument(std::string(callerName) + ": componente nao e uma instancia de PLC");
    plc::PlcRuntime* runtime = plcComponent->runtime();
    if (!runtime) throw std::invalid_argument(std::string(callerName) + ": instancia de PLC sem artefato/worker carregado");
    return *runtime;
}

std::string SimulationSession::plcGetVariable(uint32_t componentIndex, const std::string& qualifiedName) {
    return runViaCommandQueue([componentIndex, qualifiedName](SimulationSession& self) {
        return self.requirePlcRuntimeUnlocked(componentIndex, "plcGetVariable").get(qualifiedName);
    });
}

std::string SimulationSession::plcSetVariable(uint32_t componentIndex, const std::string& qualifiedName, const std::string& value) {
    return runViaCommandQueue([componentIndex, qualifiedName, value](SimulationSession& self) {
        return self.requirePlcRuntimeUnlocked(componentIndex, "plcSetVariable").set(qualifiedName, value);
    });
}

std::string SimulationSession::plcForceVariable(uint32_t componentIndex, const std::string& qualifiedName, const std::string& value) {
    return runViaCommandQueue([componentIndex, qualifiedName, value](SimulationSession& self) {
        return self.requirePlcRuntimeUnlocked(componentIndex, "plcForceVariable").force(qualifiedName, value);
    });
}

std::string SimulationSession::plcUnforceVariable(uint32_t componentIndex, const std::string& qualifiedName) {
    return runViaCommandQueue([componentIndex, qualifiedName](SimulationSession& self) {
        return self.requirePlcRuntimeUnlocked(componentIndex, "plcUnforceVariable").unforce(qualifiedName);
    });
}

void SimulationSession::plcReset(uint32_t componentIndex) {
    runViaCommandQueue([componentIndex](SimulationSession& self) {
        self.requirePlcRuntimeUnlocked(componentIndex, "plcReset").reset();
    });
}

void SimulationSession::plcWarmReset(uint32_t componentIndex) {
    runViaCommandQueue([componentIndex](SimulationSession& self) {
        self.requirePlcRuntimeUnlocked(componentIndex, "plcWarmReset").warmReset();
    });
}

plc::PlcRuntimeState SimulationSession::plcRuntimeState(uint32_t componentIndex) const {
    if (componentIndex >= m_componentInstances.size() || !m_componentInstances[componentIndex]) {
        throw std::invalid_argument("plcRuntimeState: componente inexistente");
    }
    const auto* plcComponent = dynamic_cast<const plc::PlcComponent*>(m_componentInstances[componentIndex].get());
    if (!plcComponent) throw std::invalid_argument("plcRuntimeState: componente nao e uma instancia de PLC");
    const plc::PlcRuntime* runtime = plcComponent->runtime();
    return runtime ? runtime->state() : plc::PlcRuntimeState::Stopped;
}

int64_t SimulationSession::plcLastAcceptedScanTimeNs(uint32_t componentIndex) const {
    if (componentIndex >= m_componentInstances.size() || !m_componentInstances[componentIndex]) {
        throw std::invalid_argument("plcLastAcceptedScanTimeNs: componente inexistente");
    }
    const auto* plcComponent = dynamic_cast<const plc::PlcComponent*>(m_componentInstances[componentIndex].get());
    if (!plcComponent) throw std::invalid_argument("plcLastAcceptedScanTimeNs: componente nao e uma instancia de PLC");
    const plc::PlcRuntime* runtime = plcComponent->runtime();
    return runtime ? runtime->lastAcceptedSimulationTimeNs() : -1;
}

RuntimeLaunchIdentity SimulationSession::plcRuntimeIdentity(uint32_t componentIndex) const {
    if (componentIndex >= m_componentInstances.size() || !m_componentInstances[componentIndex])
        throw std::invalid_argument("plcRuntimeIdentity: componente inexistente");
    const auto* component = dynamic_cast<const plc::PlcComponent*>(m_componentInstances[componentIndex].get());
    if (!component) throw std::invalid_argument("plcRuntimeIdentity: componente nao e uma instancia de PLC");
    return component->runtimeIdentity();
}

std::shared_ptr<const simulation::SimulationPlan> SimulationSession::simulationPlan() {
    if (!m_scheduler.isRunning()) publishSimulationPlan();
    std::lock_guard<std::mutex> lock(m_planMutex);
    return m_publishedPlan;
}

void SimulationSession::enqueueCommand(CommandQueue::Command command) {
    if (!m_scheduler.hasOwnerWorker() || m_scheduler.isCurrentThreadWorker()) {
        // Sem worker viva não há com quem competir por m_netlist/m_componentInstances -- aplicar
        // direto aqui (thread de IPC) é seguro E evita bloquear pra sempre esperando uma thread que
        // não existe. Cobre o caso mais comum: editar o circuito (addComponent/connectWire/
        // setProperty/etc.) ANTES do usuário apertar "play" pela primeira vez, ou depois de parar.
        //
        // O segundo caso (bug real de desempenho achado 2026-07-19 perfilando o Core ao vivo): quem
        // chamou já É a própria thread do Scheduler (ex.: código do MCU rodando dentro de
        // `onPollEvent()`, que é um callback síncrono de `scheduleAt`) -- enfileirar aqui seria
        // `runViaCommandQueue` alocar uma `std::promise` e bloquear em `future.get()` esperando esta
        // MESMA thread se desbloquear sozinha na próxima iteração de drenagem, sem nenhum outro
        // consumidor concorrente possível nesse caso. Aplicar direto preserva o mesmo contrato
        // observável (síncrono do ponto de vista de quem chama) sem a alocação/fila/espera.
        auto application=m_commandQueue.beginDirect();
        command(*this);
        (void)application.acceptedAt(m_scheduler.nowNs());
        return;
    }
    const CommandQueue::PushResult result = m_commandQueue.push(std::move(command));
    if (result == CommandQueue::PushResult::Full) {
        throw std::runtime_error("fila de comandos atingiu a capacidade do ResourceBudget");
    }
    if (result == CommandQueue::PushResult::Retired)
        throw std::runtime_error("dominio de comandos aposentado");
    if (result == CommandQueue::PushResult::First) m_scheduler.notifyCommandPending();
}

void SimulationSession::drainCommandQueue() {
    // Chamado a cada iteração do settle, quase sempre com a fila vazia: nem constrói o deque. O
    // std::deque do MSVC aloca já no construtor padrão (medido: 1 alocação por deque vazio), e o
    // `return {}` do takeAll() custava uma alocação e uma liberação por iteração (~0,6% da thread).
    if (!m_commandQueue.hasPending()) return;
    auto application=m_commandQueue.takeForApplication();
    if(!application)return;
    for(CommandQueue::Command& command:application.commands()){
        application.checkAccepted();
        command(*this);
    }
    (void)application.acceptedAt(m_scheduler.nowNs());
}

void SimulationSession::setTransientSettings(const TransientSettings& settings) {
    if (settings.minimumStepNs == 0 || settings.maximumStepNs < settings.minimumStepNs ||
        settings.initialStepNs < settings.minimumStepNs || settings.initialStepNs > settings.maximumStepNs ||
        !(settings.relativeTolerance > 0.0) || !(settings.absoluteTolerance > 0.0)) {
        throw std::invalid_argument("configuracao transiente invalida");
    }
    m_transientSettings = settings;
    m_scheduler.setMaximumTimeStepNs(settings.maximumStepNs);
    m_scheduler.configureAdaptiveTimeStep(settings.initialStepNs, settings.minimumStepNs, settings.adaptiveTimeStep);
    m_scheduler.setMaxNonLinearIterations(settings.maximumNewtonIterations);
}

void SimulationSession::setPerformanceProfilingEnabled(bool enabled) {
    m_performanceProfilingEnabled.store(enabled, std::memory_order_relaxed);
    m_scheduler.setProfilingEnabled(enabled);
}

void SimulationSession::resetPerformanceMetrics() {
    m_componentStamps.store(0, std::memory_order_relaxed);
    m_deviceStampNanoseconds.store(0, std::memory_order_relaxed);
    m_solverCalls.store(0, std::memory_order_relaxed);
    m_solverNanoseconds.store(0, std::memory_order_relaxed);
    m_topologyRebuilds.store(0, std::memory_order_relaxed);
    m_topologyNanoseconds.store(0, std::memory_order_relaxed);
    m_scheduler.resetMetrics();
    m_runtimeState.signals.resetMetrics();
    m_pythonRuntime.resetMetrics();
}

SimulationPerformanceSnapshot SimulationSession::performanceMetrics() const {
    const simulation::Scheduler::MetricsSnapshot schedulerMetrics = m_scheduler.metrics();
    const simulation::SignalRuntimeMetrics& signalMetrics = m_runtimeState.signals.metrics();
    return {m_performanceProfilingEnabled.load(std::memory_order_relaxed),
            m_scheduler.nowNs(), schedulerMetrics.eventsProcessed, schedulerMetrics.timeSteps,
            schedulerMetrics.settleIterations, schedulerMetrics.settleNanoseconds,
            m_componentStamps.load(std::memory_order_relaxed),
            m_deviceStampNanoseconds.load(std::memory_order_relaxed),
            m_solverCalls.load(std::memory_order_relaxed),
            m_solverNanoseconds.load(std::memory_order_relaxed),
            m_topologyRebuilds.load(std::memory_order_relaxed),
            m_topologyNanoseconds.load(std::memory_order_relaxed), schedulerMetrics.pendingEvents,
            m_acceptedTransientSteps.load(std::memory_order_relaxed),
            m_rejectedTransientSteps.load(std::memory_order_relaxed),
            signalMetrics.acceptedDynamicSteps, signalMetrics.rejectedDynamicSteps,
            signalMetrics.discontinuityEvents, signalMetrics.lastAcceptedDynamicStepNs,
            signalMetrics.lastDynamicErrorRatio, m_mnaSolver.threadCount(),
            m_mnaSolver.workerThreadCount(), m_mnaSolver.resourceBudget().maxParallelTasks,
            schedulerMetrics.maxSettleNanoseconds, schedulerMetrics.maxSettleAtNowNs,
            schedulerMetrics.advanceLimitWaitCount, schedulerMetrics.advanceLimitWaitNanoseconds,
            schedulerMetrics.pacingSleepNanoseconds, schedulerMetrics.lockstepIdleWaitNanoseconds};
}

void SimulationSession::registerKnownPluginTypes() {
    for (const std::string& typeId : m_globalCache.knownDeviceTypeIds()) {
        if(typeId==components::AudioOut::kTypeId) {
            if(const auto* old=m_globalCache.metadata().find(typeId)) {
                auto native=*old;native.propertySchema=components::AudioOut::propertySchema();
                native.readoutFormat=components::AudioOut::readoutFormat();
                m_globalCache.metadata().registerMetadata(std::move(native));
            }
        }
        m_components.replaceFactory(typeId, [this, typeId](const registry::ComponentParams& params) {
            ComponentMeta meta;
            meta.typeId = typeId;
            meta.pins = params.pinList;
            if (const registry::ComponentMetadata* metadata = m_globalCache.metadata().find(typeId)) {
                meta.propertySchema = metadata->propertySchema;
                meta.stepTimeoutMs = metadata->stepTimeoutMs;
                meta.dynamic = metadata->dynamic;
                meta.pinSpec = metadata->pinSpec;
            }
            return m_pluginRuntime.createDeviceInstance(typeId, std::move(meta), params, m_scheduler);
        });
    }
}

void SimulationSession::registerKnownMcuTypes() {
    for (const std::string& chipId : m_globalCache.knownMcuChipIds()) {
        m_mcus.replaceFactory(chipId, [this, chipId] { return m_pluginRuntime.createMcuAdapter(chipId); });
    }
}

void SimulationSession::reregisterPinsIfChanged(uint32_t componentIndex, IComponentModel* instance) {
    std::vector<std::string> newPinIds;
    for (const Pin& pin : instance->pins()) newPinIds.push_back(pin.id);

    const std::unordered_map<std::string, uint32_t>& currentSlots = m_netlist.pinSlotsOf(componentIndex);
    bool changed = currentSlots.size() != newPinIds.size();
    if (!changed) {
        for (const std::string& id : newPinIds) {
            if (currentSlots.find(id) == currentSlots.end()) {
                changed = true;
                break;
            }
        }
    }
    if (changed) m_netlist.reregisterComponentPins(componentIndex, newPinIds);
}

uint32_t SimulationSession::addComponent(const std::string& typeId, const registry::ComponentParams& params) {
    return runViaCommandQueue([typeId, params](SimulationSession& self) {
        return self.addComponentUnlocked(typeId, params);
    });
}

uint32_t SimulationSession::addComponentUnlocked(const std::string& typeId, const registry::ComponentParams& params) {
    if (m_scheduler.isRunning()) {
        throw std::runtime_error("addComponent requer simulacao parada para publicar SimulationPlan");
    }
    std::unique_ptr<IComponentModel> instance;
    if (m_components.contains(typeId)) {
        instance = m_components.create(typeId, params);
    } else if (m_mcus.contains(typeId)) {
        instance = std::make_unique<mcu::McuComponent>(m_mcus.create(typeId), m_scheduler, params.pinList);
        // Fast path de transferência I2C (ver resolveI2cTransferUnlocked): a fila/handshake da
        // arena roda numa thread de fundo por MCU, então este handler pode ser chamado de QUALQUER
        // thread -- `mcuIndex` é resolvido depois (onAssignedIndex ainda não rodou aqui), por isso
        // a lambda captura `this` e recebe o índice como parâmetro de setI2cTransferHandler no
        // ponto de chamada real (McuComponent::processI2cBurstLocked já sabe seu próprio índice).
        static_cast<mcu::McuComponent*>(instance.get())->setI2cTransferHandler(
            [this](uint32_t mcuIndex, uint32_t bus, const I2cTransfer& transfer) -> I2cTransferResult {
                /* McuComponent garante este contrato: chamada direta quando já está na worker ou
                 * chamada externa envolvida por Scheduler::synchronized(). Reentrar aqui no mesmo
                 * mutex faria a thread externa tentar travá-lo duas vezes. */
                return resolveI2cTransferUnlocked(mcuIndex, bus, transfer);
            });
    } else if (typeId == kPlcInstanceTypeId) {
        // Sem registry proprio (ao contrario de MCU/plugins) -- ha um unico "tipo" de instancia de
        // PLC nesta rodada (sem editor grafico/paleta de dispositivos PLC ainda), diferente de MCU
        // que tem N chips distintos. Sobe sem artefato (zero pinos) -- loadPlcArtifact() e' quem
        // carrega o PlcNativeModule depois, mesmo padrao de loadFirmware() do McuComponent.
        instance = std::make_unique<plc::PlcComponent>();
    } else {
        instance = m_components.create(typeId, params);
    }

    if (auto* plcComponent = dynamic_cast<plc::PlcComponent*>(instance.get())) {
        plcComponent->setPersistentIdentity(params.instanceName);
        plcComponent->setWorkerMemoryLimitBytes(m_resourceGovernor.budget().plcVmMemoryBytes);
        plcComponent->setSharedHostIsolationRequired(
            m_resourceGovernor.profile() == resources::ResourceProfile::SharedHost);
    }

    // Caminho único de hidratação: toda propriedade declarada é reaplicada pelo descriptor da
    // instância. Assim factories só precisam dos argumentos indispensáveis ao construtor e nenhum
    // medidor perde campos ao reabrir um projeto.
    for (PropertyDescriptor& descriptor : instance->propertyDescriptors()) {
        const auto value = params.properties.find(descriptor.name);
        if (value != params.properties.end() && propertyKindMatches(value->second, descriptor.schema.valueKind)) {
            descriptor.set(value->second);
        }
    }

    const uint32_t componentIndex = static_cast<uint32_t>(m_componentInstances.size());

    std::vector<std::string> pinIds;
    for (const Pin& pin : instance->pins()) pinIds.push_back(pin.id);
    m_netlist.registerComponent(componentIndex, pinIds);
    for (const Pin& pin : instance->pins()) {
        const std::optional<std::string> tunnel = instance->fallbackTunnelNameForPin(pin.id);
        if (tunnel) m_netlist.setFallbackTunnelName(m_netlist.pinSlotsOf(componentIndex).at(pin.id), *tunnel);
    }

    instance->onAssignedIndex(componentIndex);
    m_componentInstances.push_back(std::move(instance));
    const simulation::PlanDomain executionChanges = refreshComponentExecutionLists(componentIndex);
    if (!params.instanceName.empty()) m_signalAliases[params.instanceName] = componentIndex;
    for (const std::string& alias : params.signalAliases) if (!alias.empty()) m_signalAliases[alias] = componentIndex;
    m_topologyDirty = true;
    m_topologyReuseSafe = false;
    invalidatePlan(simulation::PlanDomain::Electrical | executionChanges);
    // `dirtySet()` (não `markDirty()`) -- bug real encontrado 2026-07-19 rodando
    // command_queue_session_test pela primeira vez: quando isto roda via drainCommandQueue() dentro
    // de settleUntilStableLocked(), `Scheduler::m_mutex` já está travado pela própria thread
    // (runUntil() segura o lock pelo ciclo inteiro) -- `markDirty()` tenta travar de novo por dentro
    // (mutex não-reentrante), o que lança `std::system_error` ("resource deadlock would occur") em
    // vez de travar silenciosamente. Mesmo cuidado já documentado em `sendComponentEventUnlocked`/
    // `setPropertyUnlocked` ("mutex já pertence ao wrapper"); `addComponent` foi o único dos métodos
    // migrados nesta fase que ainda chamava a versão com lock.
    m_scheduler.dirtySet().insert(componentIndex);
    return componentIndex;
}

ResolvedSignal SimulationSession::resolveSignal(const std::string& reference, std::optional<uint32_t> self) const {
    return m_scheduler.synchronized([&] { return resolveSignalUnlocked(reference, self); });
}

simulation::SignalPlan::Route SimulationSession::compileSignalRouteUnlocked(
    const std::string& reference, std::optional<uint32_t> self) const {
    std::string text;
    for (char c : reference) if (!std::isspace(static_cast<unsigned char>(c))) text.push_back(c);
    if (text.empty()) throw std::invalid_argument("referencia de sinal vazia");

    std::optional<int> msb;
    std::optional<int> lsb;
    const size_t bracket = text.find('[');
    std::string base = bracket == std::string::npos ? text : text.substr(0, bracket);
    if (bracket != std::string::npos) {
        if (text.back() != ']') throw std::invalid_argument("slice sem ] em " + reference);
        const std::string slice = text.substr(bracket + 1, text.size() - bracket - 2);
        const size_t colon = slice.find(':');
        try {
            msb = std::stoi(slice.substr(0, colon));
            lsb = colon == std::string::npos ? *msb : std::stoi(slice.substr(colon + 1));
        } catch (...) { throw std::invalid_argument("indice de barramento invalido em " + reference); }
        if (*msb < 0 || *lsb < 0 || *msb > 63 || *lsb > 63) throw std::out_of_range("indice de barramento fora de 0..63 em " + reference);
    }

    std::optional<uint32_t> component;
    std::string pinId;
    if (base.starts_with("@self.")) {
        if (!self) throw std::invalid_argument("@self usado fora de um componente");
        component = *self;
        pinId = base.substr(6);
    } else if (const size_t dot = base.find('.'); dot != std::string::npos) {
        const auto alias = m_signalAliases.find(base.substr(0, dot));
        if (alias == m_signalAliases.end()) throw std::invalid_argument("componente desconhecido: " + base.substr(0, dot));
        component = alias->second;
        pinId = base.substr(dot + 1);
    } else if (const auto alias = m_signalAliases.find(base); alias != m_signalAliases.end()) {
        component = alias->second;
    }

    std::vector<uint32_t> slots;
    std::vector<int> bitIndices;
    if (component) {
        const auto& byId = m_netlist.pinSlotsOf(*component);
        if (!pinId.empty()) {
            const auto pin = byId.find(pinId);
            if (pin == byId.end()) throw std::invalid_argument("pino desconhecido: " + base);
            slots.push_back(pin->second);
        } else if (msb) {
            const int step = *msb >= *lsb ? 1 : -1;
            for (int bit = *lsb;; bit += step) {
                const auto pin = byId.find("bit-" + std::to_string(bit));
                if (pin == byId.end()) throw std::out_of_range("bit " + std::to_string(bit) + " inexistente em " + base);
                slots.push_back(pin->second);
                bitIndices.push_back(bit);
                if (bit == *msb) break;
            }
        } else {
            for (int bit = 0; bit < 64; ++bit) {
                const auto pin = byId.find("bit-" + std::to_string(bit));
                if (pin == byId.end()) break;
                slots.push_back(pin->second);
                bitIndices.push_back(bit);
            }
            if (slots.empty() && byId.size() == 1) slots.push_back(byId.begin()->second);
            if (slots.empty()) throw std::invalid_argument("componente nao representa sinal unico/barramento: " + base);
        }
    } else if (const auto tunnel = m_netlist.tunnelSlot(base)) {
        if (msb && (*msb != 0 || *lsb != 0)) throw std::out_of_range("sinal escalar nao possui esse indice: " + reference);
        slots.push_back(*tunnel);
    } else {
        for (uint32_t i : m_activeComponentIndices) {
            const auto& byId = m_netlist.pinSlotsOf(i);
            const auto pin = byId.find(base);
            if (pin == byId.end()) continue;
            if (!slots.empty()) throw std::invalid_argument("sinal ambiguo: " + base);
            slots.push_back(pin->second);
        }
        if (slots.empty()) throw std::invalid_argument("sinal nao encontrado: " + base);
    }

    simulation::SignalPlan::Route route;
    route.descriptor.source = reference;
    route.descriptor.label = reference;
    route.descriptor.width = static_cast<uint16_t>(slots.size());
    route.descriptor.msb = static_cast<int16_t>(msb.value_or(static_cast<int>(slots.size()) - 1));
    route.descriptor.lsb = static_cast<int16_t>(lsb.value_or(0));
    route.descriptor.kind = slots.size() == 1 ? SignalValueKind::Analog : SignalValueKind::Unsigned;
    route.nodeIndices.reserve(slots.size());
    for (uint32_t slot : slots) {
        if (slot >= m_topology.slotToNode.size()) throw std::runtime_error("topologia ainda nao resolvida para " + reference);
        route.nodeIndices.push_back(m_topology.slotToNode[slot]);
    }
    return route;
}

ResolvedSignal SimulationSession::sampleSignalRouteUnlocked(const simulation::SignalPlan::Route& route) const {
    ResolvedSignal result;
    result.descriptor = route.descriptor;
    result.elements.reserve(route.nodeIndices.size());
    for (uint32_t node : route.nodeIndices) result.elements.push_back(m_nodeVoltages.at(node));
    return result;
}

ResolvedSignal SimulationSession::resolveSignalUnlocked(const std::string& reference,
                                                         std::optional<uint32_t> self) const {
    return sampleSignalRouteUnlocked(compileSignalRouteUnlocked(reference, self));
}

void SimulationSession::rebuildSignalRoutesIfNeeded() {
    if (!m_signalRoutesDirty) return;
    std::vector<simulation::SignalPlan::Subscriber> resolved;
    resolved.reserve(m_signalSubscribers.size());
    for (uint32_t componentIndex : m_signalSubscribers) {
        IComponentModel* component = m_componentInstances[componentIndex].get();
        simulation::SignalPlan::Subscriber subscriber;
        subscriber.componentIndex = componentIndex;
        const std::vector<SignalSubscription> subscriptions = component->signalSubscriptions();
        subscriber.channels.reserve(subscriptions.size());
        for (const SignalSubscription& subscription : subscriptions) {
            simulation::SignalPlan::Route route =
                compileSignalRouteUnlocked(subscription.source, componentIndex);
            route.descriptor.channelId = subscription.channelId;
            route.descriptor.label = subscription.label.empty() ? subscription.source : subscription.label;
            route.descriptor.kind = subscription.requestedKind;
            subscriber.channels.push_back(std::move(route));
        }
        resolved.push_back(std::move(subscriber));
    }
    m_runtimeState.resolvedSignalSubscribers = std::move(resolved);
    for (auto& [ownerId, condition] : m_pauseConditions) {
        (void)ownerId;
        for (auto& [reference, route] : condition.signalRoutes) {
            route = compileSignalRouteUnlocked(reference, std::nullopt);
        }
    }
    m_signalRoutesDirty = false;
    m_mcuObserversDirty = true;
}

void SimulationSession::acquireSubscribedSignalsUnlocked(uint64_t timestampNs) {
    for (const simulation::SignalPlan::Subscriber& subscriber : m_runtimeState.resolvedSignalSubscribers) {
        IComponentModel* component = m_componentInstances[subscriber.componentIndex].get();
        if (!component->wantsResolvedSignalSample(timestampNs)) continue;
        // Mesmo conteúdo de sampleSignalRouteUnlocked(), escrito por cima da amostra anterior: as
        // atribuições reaproveitam a capacidade das strings e dos vetores, sem alocar por amostra.
        if (m_signalSampleScratch.size() < subscriber.channels.size())
            m_signalSampleScratch.resize(subscriber.channels.size());
        for (size_t channel = 0; channel < subscriber.channels.size(); ++channel) {
            const simulation::SignalPlan::Route& route = subscriber.channels[channel];
            ResolvedSignal& value = m_signalSampleScratch[channel];
            value.descriptor = route.descriptor;
            value.elements.clear();
            for (uint32_t node : route.nodeIndices) value.elements.push_back(m_nodeVoltages.at(node));
        }
        component->onResolvedSignalSample(
            timestampNs, std::span<const ResolvedSignal>(m_signalSampleScratch.data(), subscriber.channels.size()));
    }
}

void SimulationSession::setPauseCondition(const std::string& ownerId, const std::string& expression) {
    PauseExpression compiled = PauseExpression::compile(expression);
    m_scheduler.synchronized([&] {
        PauseConditionState next;
        if (!compiled.empty()) {
            // Validação semântica antes de iniciar; não arma bordas com esta leitura.
            compiled.evaluate([this, &next](PauseSignalMode mode, const std::string& reference) -> PauseScalar {
                if (mode == PauseSignalMode::Current) {
                    const auto alias = m_signalAliases.find(reference);
                    if (alias == m_signalAliases.end()) throw std::invalid_argument("componente de corrente não encontrado: " + reference);
                    IComponentModel* component = m_componentInstances.at(alias->second).get();
                    const auto current = component ? component->current() : std::nullopt;
                    if (!current) throw std::invalid_argument("componente não expõe corrente: " + reference);
                    next.currentComponents[reference] = alias->second;
                    return *current;
                }
                simulation::SignalPlan::Route route = compileSignalRouteUnlocked(reference, std::nullopt);
                const ResolvedSignal signal = sampleSignalRouteUnlocked(route);
                next.signalRoutes[reference] = std::move(route);
                if (mode == PauseSignalMode::Digital || mode == PauseSignalMode::Rising || mode == PauseSignalMode::Falling)
                    return signal.unsignedValue() != 0;
                if (signal.elements.size() == 1) return signal.elements.front();
                return signal.unsignedValue();
            });
            compiled.resetEdges();
        }
        if (compiled.empty()) m_pauseConditions.erase(ownerId);
        else {
            next.expression = std::move(compiled);
            m_pauseConditions[ownerId] = std::move(next);
        }
        m_mcuObserversDirty = true; // as bordas dos nós citados passam (ou deixam) de importar
        for (uint32_t i : m_mcuComponentIndices) m_scheduler.dirtySet().insert(i);
    });
}

void SimulationSession::applySignalActuatorsUnlocked() {
    for (const simulation::SignalPlan::BridgeBinding& binding : m_runtimeState.electricalSignalBridges) {
        const uint32_t componentIndex = binding.definition.componentIndex;
        if (componentIndex >= m_componentInstances.size() || !m_componentInstances[componentIndex]) continue;
        bool changed = false;
        switch (binding.definition.kind) {
        case simulation::ElectricalSignalBridgeKind::ControlledVoltageSource:
            changed = static_cast<components::SignalControlledVoltageSource*>(m_componentInstances[componentIndex].get())
                          ->setCommand(m_runtimeState.signals.real(binding.signal));
            break;
        case simulation::ElectricalSignalBridgeKind::ControlledCurrentSource:
            changed = static_cast<components::SignalControlledCurrentSource*>(m_componentInstances[componentIndex].get())
                          ->setCommand(m_runtimeState.signals.real(binding.signal));
            break;
        case simulation::ElectricalSignalBridgeKind::DigitalOutput:
            changed = static_cast<components::SignalDigitalOutput*>(m_componentInstances[componentIndex].get())
                          ->setCommand(m_runtimeState.signals.boolean(binding.signal));
            break;
        default:
            break;
        }
        if (changed) m_scheduler.dirtySet().insert(componentIndex);
    }
}

void SimulationSession::advanceDynamicComponentsUnlocked(uint64_t acceptedDeltaNs) {
    if (acceptedDeltaNs == 0 || m_dynamicComponentIndices.empty()) return;
    for (const uint32_t index : m_dynamicComponentIndices) {
        uint64_t& accumulated = m_dynamicAccumulatedNs[index];
        accumulated += acceptedDeltaNs;
        if (accumulated < kDynamicComponentTickNs) continue;
        // Entrega o acumulado (não só o delta do último passo aceito) -- o consumidor real
        // (simulide-complex/src/lib.c::post_step) só faz `elapsed_ns += dt_ns`, então lotes maiores
        // e mais raros são equivalentes a muitos pequenos, sem perda de precisão temporal.
        m_componentInstances[index]->postStep(accumulated);
        accumulated = 0;
    }
}

void SimulationSession::publishElectricalSensorsToSignalUnlocked() {
    for (const simulation::SignalPlan::BridgeBinding& binding : m_runtimeState.electricalSignalBridges) {
        const uint32_t componentIndex = binding.definition.componentIndex;
        if (componentIndex >= m_componentInstances.size() || !m_componentInstances[componentIndex]) continue;
        switch (binding.definition.kind) {
        case simulation::ElectricalSignalBridgeKind::VoltageSensor:
            m_runtimeState.signals.setExternalReal(
                binding.definition.signalBlockId,
                static_cast<components::SignalVoltageSensor*>(m_componentInstances[componentIndex].get())->measuredValue());
            break;
        case simulation::ElectricalSignalBridgeKind::CurrentSensor:
            m_runtimeState.signals.setExternalReal(
                binding.definition.signalBlockId,
                static_cast<components::SignalCurrentSensor*>(m_componentInstances[componentIndex].get())->measuredValue());
            break;
        case simulation::ElectricalSignalBridgeKind::DigitalInput:
            m_runtimeState.signals.setExternalBool(
                binding.definition.signalBlockId,
                static_cast<components::SignalDigitalInput*>(m_componentInstances[componentIndex].get())->measuredValue());
            break;
        default:
            break;
        }
    }
}

void SimulationSession::onStableStepUnlocked(uint64_t timestampNs) {
    m_runtimeState.virtualTimeNs = timestampNs;
    for(uint32_t index:m_oscilloscopeIndices)
        static_cast<components::Oscope*>(m_componentInstances[index].get())->sampleAcceptedAt(timestampNs);
    for(uint32_t index:m_audioOutIndices)
        static_cast<components::AudioOut*>(m_componentInstances[index].get())->sampleAcceptedAt(timestampNs);
    publishElectricalSensorsToSignalUnlocked();
    publishHartOutputsToSignalUnlocked();
    publishElectricalBridgeSensorsToSignalUnlocked();
    m_runtimeState.signals.executeUntil(timestampNs);
    if (!m_pythonDuePeriods.empty()) {
        std::vector<uint64_t> due(m_pythonDuePeriods.begin(), m_pythonDuePeriods.end());
        m_pythonDuePeriods.clear();
        std::sort(due.begin(), due.end());
        for (const uint64_t periodNs : due) runPythonBatchUnlocked(timestampNs, periodNs);
        schedulePythonScansUnlocked(timestampNs);
    }
    std::vector<std::pair<uint32_t, std::string>> eventActivations;
    const auto uppercaseEventName = [](std::string value) {
        for (char& c : value) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        return value;
    };
    for (const auto& instance : m_runtimeState.plcInstances) {
        if (!instance.artifact || instance.componentIndex >= m_componentInstances.size() || !m_componentInstances[instance.componentIndex]) continue;
        auto* component = static_cast<plc::PlcComponent*>(m_componentInstances[instance.componentIndex].get());
        for (const auto& task : instance.artifact->taskTable) {
            if (task.intervalNs != 0 || task.eventVariable.empty()) continue;
            std::string eventName = uppercaseEventName(task.eventVariable);
            bool state = false;
            for (const auto& binding : instance.ioBindings) {
                if (binding.direction != "input" || uppercaseEventName(binding.name) != eventName) continue;
                if (!binding.signalBlockId.empty() && binding.signal) state = m_runtimeState.signals.boolean(*binding.signal);
                else {
                    plc::PlcScanRequest sample;
                    component->appendElectricalInputs(sample, {});
                    const auto value = sample.inputs.find(eventName);
                    state = value != sample.inputs.end() && value->second == "TRUE";
                }
                break;
            }
            bool& previous = m_plcEventPrevious[instance.componentIndex][eventName];
            if (state && !previous) eventActivations.emplace_back(instance.componentIndex, task.name);
            previous = state;
        }
    }
    if (!eventActivations.empty()) runPlcEventBatchUnlocked(timestampNs, eventActivations);
    // Process inputs must reach HART field devices during normal simulation.
    // Sampling only inside hartTransact left the LCD and loop current frozen
    // until an external HART master happened to issue a command.
    sampleHartInputsFromSignalUnlocked();
    // Depois de todo o trabalho de sinal deste instante (blocos, eventos PLC, HART): a linha gravada
    // é o valor que vale em t, na resolução real do bloco -- nunca na cadência da tela.
    m_signalRecorder.record(timestampNs, m_runtimeState.sessionExecutionId, m_runtimeState.signals, m_seriesResolver);
    scheduleNextSignalBoundaryUnlocked(timestampNs);
    if (m_telemetryRequestPending.load(std::memory_order_acquire)) publishTelemetrySnapshotIfRequested(timestampNs);
    else publishSnapshotWhenDue();
    acquireSubscribedSignalsUnlocked(timestampNs);
    scheduleNativeSamplingUnlocked();
    for (auto& [ownerId, condition] : m_pauseConditions) try {
        PauseEvaluation evaluation = condition.expression.evaluate([this, &condition](PauseSignalMode mode, const std::string& reference) -> PauseScalar {
            if (mode == PauseSignalMode::Current) {
                const auto compiled = condition.currentComponents.find(reference);
                if (compiled == condition.currentComponents.end())
                    throw std::invalid_argument("handle de corrente nao compilado: " + reference);
                IComponentModel* component = m_componentInstances.at(compiled->second).get();
                const auto current = component ? component->current() : std::nullopt;
                if (!current) throw std::invalid_argument("componente não expõe corrente: " + reference);
                return *current;
            }
            const auto compiled = condition.signalRoutes.find(reference);
            if (compiled == condition.signalRoutes.end())
                throw std::invalid_argument("handle de sinal nao compilado: " + reference);
            const ResolvedSignal signal = sampleSignalRouteUnlocked(compiled->second);
            if (mode == PauseSignalMode::Digital || mode == PauseSignalMode::Rising || mode == PauseSignalMode::Falling)
                return signal.unsignedValue() != 0;
            if (signal.elements.size() == 1) return signal.elements.front();
            return signal.unsignedValue();
        });
        if (evaluation.value && !condition.wasTrue) {
            m_scheduler.pause();
            if (m_pauseTriggeredCallback) m_pauseTriggeredCallback({ownerId, timestampNs, condition.expression.source(), std::move(evaluation.resolvedValues)});
        }
        condition.wasTrue = evaluation.value;
        condition.errorReported = false;
    } catch (const PauseExpressionError& error) {
        m_scheduler.pause();
        if (!condition.errorReported && m_pauseTriggeredCallback) {
            m_pauseTriggeredCallback({ownerId, timestampNs, condition.expression.source(), {},
                "coluna " + std::to_string(error.column) + ": " + error.what()});
        }
        condition.errorReported = true;
    } catch (const std::exception& error) {
        m_scheduler.pause();
        if (!condition.errorReported && m_pauseTriggeredCallback) m_pauseTriggeredCallback({ownerId, timestampNs, condition.expression.source(), {}, error.what()});
        condition.errorReported = true;
        std::fprintf(stderr, "[PauseCondition] avaliação falhou em %llu ns: %s\n", static_cast<unsigned long long>(timestampNs), error.what());
    }
}

std::vector<std::vector<uint8_t>> SimulationSession::captureComponentTelemetryStatesUnlocked(
    const std::vector<uint32_t>& componentIndices,
    const std::unordered_map<uint32_t, uint32_t>& historySubscriptions) const {
    // Blocos de controle não guardam a própria saída (o valor vive em slots densos do
    // `SignalRuntime`); refrescar aqui é o que os torna legíveis pela mesma telemetria de qualquer
    // instrumento -- e só para os componentes de fato assinados, nunca o projeto inteiro.
    const_cast<SimulationSession*>(this)->sampleSignalMathOutputsUnlocked(componentIndices);
    std::vector<std::vector<uint8_t>> states;
    states.reserve(componentIndices.size());
    for (uint32_t componentIndex : componentIndices) {
        if (componentIndex >= m_componentInstances.size() || !m_componentInstances[componentIndex])
            throw std::runtime_error("getComponentTelemetryStates: componente removido");

        IComponentModel& instance = *m_componentInstances[componentIndex];
        if (historySubscriptions.contains(componentIndex)) {
            // Oscope's compact telemetry ABI deliberately contains latest
            // channel values only. A history subscriber opts into the full
            // ring buffer, captured on the scheduler worker and then filtered
            // by the IPC reader using its acknowledged timestamp.
            const size_t channels = historySubscriptions.at(componentIndex);
            if (channels == 0 || channels > 32)
                throw std::invalid_argument("historico de telemetria: contagem de canais invalida");
            const size_t historyCapacity = channels * components::Oscope::kHistoryCapacity * 16 + channels * 8 + 4;
            states.push_back(readComponentStateWithGrowth(instance, historyCapacity, false));
            continue;
        }
        // Python's named output readout can expose up to 64 doubles (512 bytes).
        std::array<uint8_t, 1024> compact{};
        const size_t compactWritten = instance.getTelemetryState(compact.data(), compact.size());
        if (compactWritten > 0 && compactWritten <= compact.size()) {
            states.emplace_back(compact.begin(), compact.begin() + compactWritten);
            continue;
        }
        states.push_back(readComponentStateWithGrowth(instance, 65536, true));
    }
    return states;
}

void SimulationSession::publishTelemetrySnapshotIfRequested(uint64_t timestampNs) {
    std::vector<uint32_t> subscriptions;
    std::unordered_map<uint32_t, uint32_t> historySubscriptions;
    uint64_t requestedGeneration = 0;
    {
        std::lock_guard<std::mutex> lock(m_telemetrySnapshotMutex);
        m_telemetryRequestPending.store(false, std::memory_order_release);
        if (m_telemetryRequestedGeneration == m_telemetryPublishedGeneration) return;
        requestedGeneration = m_telemetryRequestedGeneration;
        subscriptions.assign(m_telemetrySubscriptions.begin(), m_telemetrySubscriptions.end());
        historySubscriptions = m_telemetryHistorySubscriptions;
    }
    std::sort(subscriptions.begin(), subscriptions.end());
    publishSnapshot(); // as tensões do mesmo instante dos estados

    auto snapshot = std::make_shared<ComponentTelemetrySnapshot>();
    snapshot->planGeneration = m_runtimeState.planGeneration;
    snapshot->telemetryGeneration = m_telemetryFrameGeneration.fetch_add(1, std::memory_order_relaxed) + 1;
    snapshot->timestampNs = timestampNs;
    snapshot->nodeVoltages = currentSnapshot();
    snapshot->states.resize(m_componentInstances.size());
    snapshot->historyStats.resize(m_componentInstances.size());
    const uint64_t rawFrameLimit = m_resourceGovernor.budget().telemetryQueueBytes / 2;
    uint64_t capturedBytes = 0;
    for (uint32_t componentIndex : subscriptions) {
        if (componentIndex >= m_componentInstances.size() || !m_componentInstances[componentIndex]) continue;
        try {
            std::vector<std::vector<uint8_t>> captured =
                captureComponentTelemetryStatesUnlocked({componentIndex}, historySubscriptions);
            if (captured.front().size() > rawFrameLimit - std::min(rawFrameLimit, capturedBytes)) continue;
            capturedBytes += captured.front().size();
            snapshot->states[componentIndex] = std::move(captured.front());
            if (historySubscriptions.contains(componentIndex)) {
                snapshot->historyStats[componentIndex] = instrumentHistoryStats(m_componentInstances[componentIndex].get());
            }
        } catch (const std::exception&) {
            // Um plugin defeituoso nao pode interromper a worker nem impedir os demais estados.
        }
    }

    std::lock_guard<std::mutex> lock(m_telemetrySnapshotMutex);
    m_publishedTelemetrySnapshot = std::move(snapshot);
    m_telemetryPublishedGeneration = requestedGeneration;
}

// Um circuito digital tem dezenas de milhares de soluções por segundo e a tela lê dezenas de quadros: copiar as
// tensões e perguntar a corrente a cada componente em toda solução era trabalho que ninguém via.
void SimulationSession::publishSnapshotWhenDue() {
    if (!m_snapshotTopologyStale && m_publishedSolutionGeneration == m_solutionGeneration) return;
    if (m_scheduler.isRunning() && !m_snapshotTopologyStale) {
        const auto now = std::chrono::steady_clock::now();
        if (now - m_snapshotPublishedAt < std::chrono::milliseconds(1)) return; // sai no próximo passo ou no descanso
        m_snapshotPublishedAt = now;
    }
    publishSnapshot();
}

void SimulationSession::publishSnapshot() {
    // m_publishedSnapshot só é lido/escrito sob m_snapshotMutex, SEMPRE -- mesmo aqui, onde só a
    // thread do Scheduler jamais escreve nele (produtor único): um leitor concorrente em
    // currentSnapshot() copia o mesmo shared_ptr, e ler/escrever um shared_ptr sem sincronização
    // dos DOIS lados é data race (só o refcount do control block é atômico, o ponteiro guardado em
    // m_publishedSnapshot em si não é). O trabalho caro (copiar tensões/mapeamento de pinos) fica
    // FORA das duas seções críticas abaixo, que só copiam ponteiros -- por isso duas seções curtas
    // em vez de segurar o mutex pelo tempo inteiro da função.
    //
    // O Scheduler chama isto a cada passo de tempo aceito, também quando nenhum settleStep estampou
    // (evento que não mexe no circuito, quantum do lockstep). Tensões e correntes só mudam no solve,
    // e topologia nova marca m_snapshotTopologyStale: sem solução nova, o publicado continua exato.
    if (!m_snapshotTopologyStale && m_publishedSolutionGeneration == m_solutionGeneration) return;
    m_publishedSolutionGeneration = m_solutionGeneration;
    std::shared_ptr<const std::vector<uint32_t>> slotToNode;
    std::shared_ptr<const std::vector<std::unordered_map<std::string, uint32_t>>> pinSlotsByComponent;
    bool needsTopologyCopy;
    {
        std::lock_guard<std::mutex> lock(m_snapshotMutex);
        needsTopologyCopy = m_snapshotTopologyStale || !m_publishedSnapshot;
        if (!needsTopologyCopy) {
            slotToNode = m_publishedSnapshot->slotToNode;
            pinSlotsByComponent = m_publishedSnapshot->pinSlotsByComponent;
        }
    }
    if (needsTopologyCopy) {
        // Topologia mudou (ou é a primeira publicação) -- recopia. Caso raro comparado a tensão
        // mudando (várias solve() por segundo, topologia bem mais devagar).
        slotToNode = std::make_shared<const std::vector<uint32_t>>(m_topology.slotToNode);
        pinSlotsByComponent = std::make_shared<const std::vector<std::unordered_map<std::string, uint32_t>>>(
            m_netlist.componentPinSlotsCopy());
    }

    // Um passo estável por borda de MCU: alocar três objetos por publicação (e liberar os da anterior)
    // pesava mais que copiar as tensões. Reescreve um snapshot do pool que só o pool referencia.
    std::shared_ptr<NodeVoltageSnapshot> snapshot;
    for (const std::shared_ptr<NodeVoltageSnapshot>& candidate : m_snapshotPool) {
        if (candidate.use_count() != 1) continue;
        // O último leitor soltou a referência com um decremento atômico (release); esta barreira
        // ordena as escritas abaixo depois das leituras que ele fez.
        std::atomic_thread_fence(std::memory_order_acquire);
        snapshot = candidate;
        break;
    }
    if (!snapshot) {
        snapshot = std::make_shared<NodeVoltageSnapshot>();
        if (m_snapshotPool.size() < kSnapshotPoolCapacity) m_snapshotPool.push_back(snapshot);
    }
    snapshot->nodeVoltages.assign(m_nodeVoltages.begin(), m_nodeVoltages.end());
    snapshot->slotToNode = std::move(slotToNode);
    snapshot->pinSlotsByComponent = std::move(pinSlotsByComponent);
    // Correntes dos componentes no mesmo instante das tensões: getComponentCurrent lê daqui, sem
    // disputar o mutex do Scheduler (ver componentCurrent()).
    snapshot->componentCurrents.resize(m_componentInstances.size());
    for (size_t index = 0; index < m_componentInstances.size(); ++index) {
        snapshot->componentCurrents[index] =
            m_componentInstances[index] ? m_componentInstances[index]->current() : std::nullopt;
    }

    std::lock_guard<std::mutex> lock(m_snapshotMutex);
    m_publishedSnapshot = std::move(snapshot);
    m_snapshotTopologyStale = false;
}

std::optional<double> resolveNodeVoltage(const NodeVoltageSnapshot& snapshot, uint32_t component,
                                          const std::string& pinId) {
    if (!snapshot.pinSlotsByComponent || component >= snapshot.pinSlotsByComponent->size()) return std::nullopt;
    const std::unordered_map<std::string, uint32_t>& slots = (*snapshot.pinSlotsByComponent)[component];
    const auto slotIt = slots.find(pinId);
    if (slotIt == slots.end()) return std::nullopt;
    if (!snapshot.slotToNode || slotIt->second >= snapshot.slotToNode->size()) return std::nullopt;
    const uint32_t node = (*snapshot.slotToNode)[slotIt->second];
    if (node >= snapshot.nodeVoltages.size()) return std::nullopt;
    return snapshot.nodeVoltages[node];
}

void SimulationSession::connectWire(uint32_t componentA, const std::string& pinIdA, uint32_t componentB,
                                     const std::string& pinIdB) {
    runViaCommandQueue([componentA, pinIdA, componentB, pinIdB](SimulationSession& self) {
        self.connectWireUnlocked(componentA, pinIdA, componentB, pinIdB);
    });
}

/** Nome AO VIVO do túnel nesta instância (`Netlist::tunnelNameOfSlot`, nunca
 * `components::Tunnel::name()` -- este só reflete o que foi persistido via getState/setState,
 * fica vazio pra toda renomeação feita durante a sessão atual via `setTunnelName`). String vazia
 * pra qualquer componente que não seja `connectors.tunnel` (sem pino "pin" no Netlist). */
std::string SimulationSession::liveTunnelNameUnlocked(uint32_t componentIndex) const {
    const auto& slots = m_netlist.pinSlotsOf(componentIndex);
    const auto slot = slots.find("pin");
    if (slot == slots.end()) return {};
    return m_netlist.tunnelNameOfSlot(slot->second);
}

void SimulationSession::connectWireUnlocked(uint32_t componentA, const std::string& pinIdA, uint32_t componentB,
                                             const std::string& pinIdB) {
    if (m_scheduler.isRunning()) {
        throw std::runtime_error("connectWire requer simulacao parada para publicar ElectricalPlan");
    }
    // Ids que não são componentes da netlist viram mensagem clara (antes: `vector<bool>::at` estourava
    // com "invalid vector<bool> subscript"). A instância EXTERNA de um subcircuito (id com
    // `kSubcircuitInstanceFlag`) não tem pinos próprios: quem liga usa o componente interno devolvido em
    // exposedPins/exposedSignalPins, então chegar aqui com ela significa pino fora da interface.
    for (const auto& [component, pinId] : {std::pair<uint32_t, const std::string&>{componentA, pinIdA},
                                           std::pair<uint32_t, const std::string&>{componentB, pinIdB}}) {
        if (isSubcircuitInstance(component)) {
            throw std::invalid_argument("SimulationSession::connectWire: o pino \"" + pinId +
                                        "\" não existe na interface do subcircuito (instância " +
                                        std::to_string(component) + ")");
        }
        if (component >= m_componentInstances.size())
            throw std::invalid_argument("SimulationSession::connectWire: componente inexistente: " +
                                        std::to_string(component));
    }
    if (m_netlist.isComponentRemoved(componentA) || m_netlist.isComponentRemoved(componentB) ||
        !m_componentInstances[componentA] || !m_componentInstances[componentB])
        throw std::invalid_argument("SimulationSession::connectWire: componente removido");
    // Arquivos de autoria antigos e alguns packages genéricos usam `pin-N`, enquanto a factory
    // elétrica pode publicar ids semânticos (`p1`, `p2`, `out`...). Preserve primeiro o id exato;
    // o fallback posicional só é aceito para o formato genérico estrito e dentro do span real.
    const auto resolveSlot = [this](uint32_t component, const std::string& pinId) -> uint32_t {
        const auto& slots = m_netlist.pinSlotsOf(component);
        if (const auto exact = slots.find(pinId); exact != slots.end()) return exact->second;
        constexpr std::string_view prefix{"pin-"};
        if (!pinId.starts_with(prefix)) throw std::out_of_range("pin inexistente: " + pinId);
        size_t consumed = 0;
        unsigned long oneBased = 0;
        try { oneBased = std::stoul(pinId.substr(prefix.size()), &consumed); }
        catch (const std::exception&) { throw std::out_of_range("pin inexistente: " + pinId); }
        if (consumed != pinId.size() - prefix.size() || oneBased == 0)
            throw std::out_of_range("pin inexistente: " + pinId);
        const std::span<Pin> pins = m_componentInstances.at(component)->pins();
        if (oneBased > pins.size()) throw std::out_of_range("pin inexistente: " + pinId);
        return slots.at(pins[oneBased - 1].id);
    };
    const auto resolveEndpoint = [&](uint32_t component, const std::string& pinId) {
        std::vector<uint32_t> slots;
        if (const auto busPins = m_componentInstances.at(component)->busEndpointPinIds(pinId)) {
            slots.reserve(busPins->size());
            for (const std::string& bitPin : *busPins) slots.push_back(resolveSlot(component, bitPin));
        } else {
            slots.push_back(resolveSlot(component, pinId));
        }
        return slots;
    };
    // Detecta domínio ANTES de qualquer resolução elétrica: um `(componente,pinId)` que resolve
    // como Signal Graph port nunca deveria disparar a exceção elétrica "pin inexistente" só porque
    // não está em `Netlist::pinSlotsOf`. Mesma entrada IPC (`connectWire`/`applyWireTopologyTransaction`)
    // pros dois domínios -- nunca um segundo mecanismo de fiação, ver `SignalWireDefinition`.
    const std::optional<SignalPortDescriptor> signalPortA = findSignalPortUnlocked(componentA, pinIdA);
    const std::optional<SignalPortDescriptor> signalPortB = findSignalPortUnlocked(componentB, pinIdB);
    if (signalPortA && signalPortB) {
        connectSignalWireUnlocked(componentA, *signalPortA, componentB, *signalPortB);
        return;
    }
    if (signalPortA || signalPortB) {
        // O outro lado nem tem esse pino: diga isso (não "domínio incompatível").
        const uint32_t otherComponent = signalPortA ? componentB : componentA;
        const std::string& otherPin = signalPortA ? pinIdB : pinIdA;
        try {
            resolveEndpoint(otherComponent, otherPin);
        } catch (const std::out_of_range&) {
            throw std::invalid_argument(std::string("SimulationSession::connectWire: o componente ") +
                                        m_componentInstances[otherComponent]->typeId() + " não tem o pino \"" +
                                        otherPin + "\"");
        }
        throw std::invalid_argument(
            "SimulationSession::connectWire: não é possível ligar uma porta Signal Graph a um pino elétrico ("
            + pinIdA + " / " + pinIdB + ")");
    }
    const std::vector<uint32_t> slotsA = resolveEndpoint(componentA, pinIdA);
    const std::vector<uint32_t> slotsB = resolveEndpoint(componentB, pinIdB);
    if (slotsA.size() != slotsB.size()) {
        throw std::invalid_argument("larguras de barramento incompatíveis: " + std::to_string(slotsA.size()) +
                                    " e " + std::to_string(slotsB.size()));
    }
    const bool wasDirty = m_topologyDirty;
    for (size_t i = 0; i < slotsA.size(); ++i) m_netlist.connectWire(slotsA[i], slotsB[i]);
    m_topologyDirty = true;
    if (!wasDirty) m_topologyReuseSafe = true;
    ++m_wireTopologyRevision;
    invalidatePlan(simulation::PlanDomain::Electrical);
}

bool SimulationSession::disconnectWire(uint32_t componentA, const std::string& pinIdA, uint32_t componentB,
                                        const std::string& pinIdB) {
    return runViaCommandQueue([componentA, pinIdA, componentB, pinIdB](SimulationSession& self) {
        return self.disconnectWireUnlocked(componentA, pinIdA, componentB, pinIdB);
    });
}

bool SimulationSession::disconnectWireUnlocked(uint32_t componentA, const std::string& pinIdA, uint32_t componentB,
                                                const std::string& pinIdB) {
    if (m_scheduler.isRunning()) {
        throw std::runtime_error("disconnectWire requer simulacao parada para publicar ElectricalPlan");
    }
    if (m_netlist.isComponentRemoved(componentA) || m_netlist.isComponentRemoved(componentB))
        throw std::invalid_argument("SimulationSession::disconnectWire: componente removido");
    // Mesma detecção de domínio de `connectWireUnlocked` -- ver comentário lá.
    const std::optional<SignalPortDescriptor> signalPortA = findSignalPortUnlocked(componentA, pinIdA);
    const std::optional<SignalPortDescriptor> signalPortB = findSignalPortUnlocked(componentB, pinIdB);
    if (signalPortA && signalPortB) {
        return disconnectSignalWireUnlocked(componentA, pinIdA, componentB, pinIdB);
    }
    if (signalPortA || signalPortB) {
        throw std::invalid_argument(
            "SimulationSession::disconnectWire: não é possível desligar uma porta Signal Graph de um pino elétrico ("
            + pinIdA + " / " + pinIdB + ")");
    }
    const auto endpointSlots = [&](uint32_t component, const std::string& pinId) {
        std::vector<uint32_t> slots;
        const auto& byId = m_netlist.pinSlotsOf(component);
        if (const auto busPins = m_componentInstances.at(component)->busEndpointPinIds(pinId)) {
            for (const std::string& bitPin : *busPins) slots.push_back(byId.at(bitPin));
        } else {
            slots.push_back(byId.at(pinId));
        }
        return slots;
    };
    const std::vector<uint32_t> slotsA = endpointSlots(componentA, pinIdA);
    const std::vector<uint32_t> slotsB = endpointSlots(componentB, pinIdB);
    if (slotsA.size() != slotsB.size())
        throw std::invalid_argument("larguras de barramento incompatíveis ao desconectar");
    bool removed = false;
    for (size_t i = 0; i < slotsA.size(); ++i) removed = m_netlist.disconnectWire(slotsA[i], slotsB[i]) || removed;
    if (removed) {
        m_topologyDirty = true;
        m_topologyReuseSafe = false;
        ++m_wireTopologyRevision;
        invalidatePlan(simulation::PlanDomain::Electrical);
    }
    return removed;
}

uint64_t SimulationSession::applyWireTopologyTransaction(uint64_t baseRevision, const std::vector<WireTopologyOperation>& operations) {
    return runViaCommandQueue([baseRevision, operations](SimulationSession& self) {
        return self.applyWireTopologyTransactionUnlocked(baseRevision, operations);
    });
}

uint64_t SimulationSession::applyWireTopologyTransactionUnlocked(uint64_t baseRevision,
                                                                   const std::vector<WireTopologyOperation>& operations) {
    if (baseRevision != m_wireTopologyRevision)
        throw std::runtime_error("topology_revision_conflict: esperado " + std::to_string(m_wireTopologyRevision) +
                                 ", recebido " + std::to_string(baseRevision));
    // Primeiro valida sem mutar. `connectWireUnlocked` contém aliases posicionais; repetir a
    // resolução aqui seria uma segunda regra, então uma cópia barata do Netlist funciona também
    // como staging.
    simulation::Netlist staged = m_netlist;
    const std::vector<SignalWireDefinition> signalWiresBefore = m_signalWires;
    const bool dirtyBefore = m_topologyDirty;
    const bool reuseSafeBefore = m_topologyReuseSafe;
    const uint64_t revisionBefore = m_wireTopologyRevision;
    uint64_t authoringRevisionBefore = 0;
    uint64_t electricalRevisionBefore = 0;
    simulation::PlanInvalidation invalidationBefore;
    {
        std::lock_guard<std::mutex> lock(m_planMutex);
        authoringRevisionBefore = m_authoringRevision;
        electricalRevisionBefore = m_electricalPlanRevision;
        invalidationBefore = m_planInvalidation;
    }
    try {
        for (const WireTopologyOperation& operation : operations) {
            if (operation.kind == WireTopologyOperation::Kind::Connect) {
                connectWireUnlocked(operation.from.component, operation.from.pinId, operation.to.component, operation.to.pinId);
            } else {
                disconnectWireUnlocked(operation.from.component, operation.from.pinId, operation.to.component, operation.to.pinId);
            }
        }
    } catch (...) {
        m_netlist = std::move(staged);
        m_signalWires = signalWiresBefore;
        m_mcuCouplingDirty = true;
        ++m_bridgeTopologyRevision;
        m_topologyDirty = dirtyBefore;
        m_topologyReuseSafe = reuseSafeBefore;
        m_wireTopologyRevision = revisionBefore;
        {
            std::lock_guard<std::mutex> lock(m_planMutex);
            m_authoringRevision = authoringRevisionBefore;
            m_electricalPlanRevision = electricalRevisionBefore;
            m_planInvalidation = invalidationBefore;
        }
        throw;
    }
    m_wireTopologyRevision = revisionBefore + 1;
    return m_wireTopologyRevision;
}

void SimulationSession::setTunnelName(uint32_t component, const std::string& pinId, const std::string& oldName,
                                       const std::string& newName) {
    runViaCommandQueue([component, pinId, oldName, newName](SimulationSession& self) {
        self.setTunnelNameUnlocked(component, pinId, oldName, newName);
    });
}

void SimulationSession::setTunnelNameUnlocked(uint32_t component, const std::string& pinId, const std::string& oldName,
                                               const std::string& newName) {
    if (m_scheduler.isRunning()) {
        throw std::runtime_error("setTunnelName requer simulacao parada para publicar ElectricalPlan");
    }
    if (m_netlist.isComponentRemoved(component))
        throw std::invalid_argument("SimulationSession::setTunnelName: componente removido");
    const uint32_t slot = m_netlist.pinSlotsOf(component).at(pinId);
    m_netlist.setTunnelName(slot, oldName, newName);
    m_topologyDirty = true;
    m_topologyReuseSafe = false;
    invalidatePlan(simulation::PlanDomain::Electrical);
}

std::optional<std::string> SimulationSession::setProperty(uint32_t component, const std::string& propertyName,
                                                          const PropertyValue& value, uint64_t* appliedAtNs) {
    // Redesign de concorrência 2026-07-19 (fase 2): antes bloqueava a thread de IPC inteira em
    // `Scheduler::synchronized()` até o ciclo de settle em andamento terminar -- mesma classe do bug
    // de head-of-line-blocking já corrigido em `tryDrainUartRx` (ver
    // project_lasecsimul_drainuart_headofline_blocking_fix), só que síncrono em vez de num poll
    // contínuo. Agora enfileira e espera só o Scheduler aplicar (uma iteração de settle, não o ciclo
    // inteiro) -- mesmo contrato observável (código/mensagem de erro idênticos).
    return runViaCommandQueue([component, propertyName, value, appliedAtNs](SimulationSession& self) {
        if(self.m_runtimeState.executionActive)
            self.m_signalRecorder.requireParameterCapacity(self.m_runtimeState.virtualTimeNs);
        std::optional<std::string> error = self.setPropertyUnlocked(component, propertyName, value);
        if (!error) self.notePropertyAppliedUnlocked(component, propertyName, value, appliedAtNs);
        return error;
    });
}

void SimulationSession::notePropertyAppliedUnlocked(uint32_t component, const std::string& propertyName,
                                                    const PropertyValue& value, uint64_t* appliedAtNs) {
    // Tempo do relógio de sinal no instante em que o comando rodou: entre dois passos estáveis, logo
    // a mudança vale a partir deste t (quem calcula h = V/A no Host usa exatamente este instante).
    const uint64_t timestampNs = m_runtimeState.virtualTimeNs;
    if (appliedAtNs) *appliedAtNs = timestampNs;
    if (!m_runtimeState.executionActive) return;
    double numeric = std::numeric_limits<double>::quiet_NaN();
    if (const double* number = std::get_if<double>(&value)) numeric = *number;
    else if (const bool* flag = std::get_if<bool>(&value)) numeric = *flag ? 1.0 : 0.0;
    m_signalRecorder.noteParameter(timestampNs, m_runtimeState.sessionExecutionId, component, propertyName, numeric,
                                   m_runtimeState.signals, m_seriesResolver);
}

uint32_t SimulationSession::subscribeSeries(simulation::SeriesSubscriptionRequest request) {
    (void)m_flowControlInput.invalidate();
    runViaCommandQueue([&request](SimulationSession& self) {
        for (const simulation::SeriesChannelRequest& channel : request.channels) {
            if (channel.componentIndex >= self.m_componentInstances.size() || !self.m_componentInstances[channel.componentIndex])
                throw std::invalid_argument("subscribeSeries: componente inexistente " + std::to_string(channel.componentIndex));
            if (!self.findSignalPortUnlocked(channel.componentIndex, channel.port))
                throw std::invalid_argument("subscribeSeries: porta de sinal inexistente " + channel.port);
        }
    });
    const uint32_t subscriptionId=m_signalRecorder.subscribe(std::move(request));
    (void)m_flowControlInput.invalidate();
    return subscriptionId;
}

std::optional<SignalPortDescriptor> SimulationSession::findSignalPortUnlocked(
    uint32_t component, const std::string& portId) const {
    if (component >= m_componentInstances.size() || !m_componentInstances[component]) return std::nullopt;
    for (const SignalPortDescriptor& port : m_componentInstances[component]->signalPorts()) {
        if (port.id == portId) return port;
    }
    return std::nullopt;
}

void SimulationSession::connectSignalWireUnlocked(uint32_t componentA, const SignalPortDescriptor& portA,
                                                    uint32_t componentB, const SignalPortDescriptor& portB) {
    // `connectors.signal_tunnel` (fronteira de `.lssubcircuit`, ver SignalTunnel.hpp) é um RELAY,
    // não um produtor/consumidor: o MESMO port declarado "Input" (pro lado de fora, que precisa
    // dirigi-lo) também precisa servir de FONTE pro fio interno que lê o valor que atravessou a
    // fronteira -- e vice-versa pra um tunnel "Output". Por isso, e SÓ pra este typeId (mesma
    // exceção estrutural que `connectors.tunnel`/`connectors.junction` já recebem no domínio
    // elétrico -- nunca genérica pra qualquer componente comum), o papel efetivo de um endpoint
    // tunnel é o COMPLEMENTAR do outro lado, não sua própria `direction` declarada. Encadear dois
    // tunnels direto um no outro (raro) cai no caso normal abaixo, sem ambiguidade adicional.
    const auto isRelayTunnel = [this](uint32_t component) {
        const std::string_view typeId(m_componentInstances.at(component)->typeId());
        return typeId == "connectors.signal_tunnel";
    };
    const bool aIsTunnel = m_componentInstances.at(componentA) && isRelayTunnel(componentA);
    const bool bIsTunnel = m_componentInstances.at(componentB) && isRelayTunnel(componentB);
    SignalPortDirection effectiveA = portA.direction;
    SignalPortDirection effectiveB = portB.direction;
    if (aIsTunnel && !bIsTunnel) {
        effectiveA = portB.direction == SignalPortDirection::Output ? SignalPortDirection::Input : SignalPortDirection::Output;
    } else if (bIsTunnel && !aIsTunnel) {
        effectiveB = portA.direction == SignalPortDirection::Output ? SignalPortDirection::Input : SignalPortDirection::Output;
    } else if (aIsTunnel && bIsTunnel && portA.direction == portB.direction) {
        // Encadeamento tunnel-a-tunnel com o MESMO papel de fronteira declarado -- o caso real de
        // reexpor o limite de um subcircuito aninhado através de outro tunnel no nível de fora
        // (ex: um tunnel "in" do wrapper alimentando o tunnel "in" do subcircuito aninhado, ambos
        // legitimamente "Input" na SUA PRÓPRIA fronteira local). Sem nenhum terceiro sinal pra
        // derivar a direção, a ordem de autoria do fio (`componentA`/`pinIdA` é sempre o "from" --
        // ver `expandSubcircuit`'s `resolveEndpoint`/`connectWireUnlocked(from..., to...)`) decide:
        // A relay pra B, sempre.
        effectiveA = SignalPortDirection::Output;
        effectiveB = SignalPortDirection::Input;
    }
    if (effectiveA == effectiveB) {
        throw std::invalid_argument(effectiveA == SignalPortDirection::Output
            ? "SimulationSession::connectWire: não é possível ligar duas portas Signal Graph Output"
            : "SimulationSession::connectWire: não é possível ligar duas portas Signal Graph Input");
    }
    const bool aIsOutput = effectiveA == SignalPortDirection::Output;
    const SignalPortDescriptor& sourcePort = aIsOutput ? portA : portB;
    const SignalPortDescriptor& targetPort = aIsOutput ? portB : portA;
    const uint32_t sourceComponent = aIsOutput ? componentA : componentB;
    const uint32_t targetComponent = aIsOutput ? componentB : componentA;
    if (sourcePort.kind != targetPort.kind) {
        throw std::invalid_argument("SimulationSession::connectWire: tipos de sinal incompatíveis entre "
            + sourcePort.id + " e " + targetPort.id);
    }
    for (const SignalWireDefinition& existing : m_signalWires) {
        if (existing.targetComponent == targetComponent && existing.targetPort == targetPort.id) {
            throw std::invalid_argument(
                "SimulationSession::connectWire: porta Signal Graph de entrada já possui um fio conectado: "
                + targetPort.id);
        }
    }
    m_signalWires.push_back(SignalWireDefinition{sourceComponent, sourcePort.id, targetComponent, targetPort.id});
    m_mcuCouplingDirty = true;
    ++m_bridgeTopologyRevision;
    ++m_wireTopologyRevision;
    invalidatePlan(simulation::PlanDomain::Signal);
}

bool SimulationSession::disconnectSignalWireUnlocked(uint32_t componentA, const std::string& pinIdA,
                                                       uint32_t componentB, const std::string& pinIdB) {
    const auto matches = [&](const SignalWireDefinition& wire) {
        return (wire.sourceComponent == componentA && wire.sourcePort == pinIdA &&
                wire.targetComponent == componentB && wire.targetPort == pinIdB) ||
               (wire.sourceComponent == componentB && wire.sourcePort == pinIdB &&
                wire.targetComponent == componentA && wire.targetPort == pinIdA);
    };
    const auto it = std::find_if(m_signalWires.begin(), m_signalWires.end(), matches);
    if (it == m_signalWires.end()) return false;
    m_signalWires.erase(it);
    m_mcuCouplingDirty = true;
    ++m_bridgeTopologyRevision;
    ++m_wireTopologyRevision;
    invalidatePlan(simulation::PlanDomain::Signal);
    return true;
}

namespace {
/** Apenas o túnel de sinal participa do Signal Graph. */
bool isRelayTunnelTypeId(std::string_view typeId) {
    return typeId == "connectors.signal_tunnel";
}
} // namespace

simulation::SignalGraphDefinition SimulationSession::materializeSignalGraphUnlocked(
    const simulation::SignalGraphDefinition& definition) const {
    simulation::SignalGraphDefinition result = definition;
    std::unordered_set<std::string> ids;
    for (const auto& block : result.blocks) ids.insert(block.id);
    // `SignalCompiler::compile` rejeita QUALQUER input de bloco declarado sem conexão -- um Input
    // port ainda não fiado (o caso comum: acabou de ser criado, ou o autor simplesmente não ligou
    // nada nele) não pode virar um `Probe` com um `"in"` pendurado, ou a sessão inteira deixaria de
    // compilar. Resolve isso ANTES do loop de materialização: só vira `Probe` (leitura do fio) quem
    // de fato é alvo de uma entrada em `m_signalWires`; sem fio, degrada pro MESMO formato de um
    // Output não fiado (`ExternalInput` com valor default) -- semanticamente correto (sem fio =
    // sem valor upstream = fica no default/último valor ajustado), e nunca quebra o compile.
    // Só conta como "fiado" um alvo cujos DOIS lados ainda resolvem como Signal Graph port de
    // verdade -- mesmo critério de resolução do loop de conexões logo abaixo (`findSignalPortUnlocked`).
    // Sem isso, um fio cujo endpoint sumiu (porta removida por edição de propriedade, sem passar por
    // `removeComponentUnlocked`) marcaria o bloco como Probe aqui mas a conexão correspondente seria
    // silenciosamente pulada lá embaixo -- reproduzindo exatamente o mesmo "entrada sem conexao" que
    // esta materialização existe pra evitar.
    std::unordered_set<std::string> wiredInputTargets;
    std::unordered_set<uint32_t> wiredSignalComponents;
    for (const SignalWireDefinition& wire : m_signalWires) {
        if (!findSignalPortUnlocked(wire.sourceComponent, wire.sourcePort) ||
            !findSignalPortUnlocked(wire.targetComponent, wire.targetPort))
            continue;
        wiredInputTargets.insert(signalPortBlockId(wire.targetComponent, wire.targetPort));
        wiredSignalComponents.insert(wire.sourceComponent);
        wiredSignalComponents.insert(wire.targetComponent);
    }
    // Túneis de relay com o MESMO nome são a MESMA rede. No domínio elétrico o `Netlist` já funde
    // por nome (passada 1, união por grupo de túnel); no domínio de SINAL essa fusão não existia --
    // cada túnel virava um bloco isolado, então o valor simplesmente não atravessava o PAR de
    // túneis que a biblioteca Ctrl/TDPS usa para ligar um bloco ao seguinte
    // (`pid-01.out` -> túnel "pid-01.out" ... túnel "pid-01.out" -> `process-21.in`). O efeito era
    // silencioso e total: o Signal Plan compilava, a simulação rodava, e toda sonda a jusante do
    // primeiro túnel lia 0 para sempre.
    //
    // Semântica da rede, deliberadamente conservadora (ARCH-006: "fan-in exige semântica explícita
    // do domínio/bloco e nunca implica soma automática"):
    //  - exatamente UM membro alvo de fio (o que é dirigido por uma saída) = driver da rede;
    //  - os demais membros passam a LER o driver, em vez de nascerem `ExternalInput` com 0;
    //  - zero drivers (fronteira externa do subcircuito, ex. `external-40`) fica como estava --
    //    `ExternalInput` com default, que é exatamente "sem valor upstream ainda";
    //  - dois ou mais drivers seria fan-in sem semântica declarada: a rede é deixada intocada, sem
    //    inventar soma nem eleger um vencedor arbitrário.
    const auto relaySignalBlockIdOf = [&](uint32_t index) -> std::string {
        const std::vector<SignalPortDescriptor> ports = m_componentInstances[index]->signalPorts();
        return ports.empty() ? std::string{} : signalPortBlockId(index, ports.front().id);
    };
    std::unordered_map<std::string, std::vector<uint32_t>> relayTunnelsByName;
    for (uint32_t index : m_activeComponentIndices) {
        if (!m_componentInstances[index] || !isRelayTunnelTypeId(m_componentInstances[index]->typeId())) continue;
        const std::string name = static_cast<const components::SignalTunnel*>(m_componentInstances[index].get())->runtimeName();
        if (!name.empty()) relayTunnelsByName[name].push_back(index);
    }
    // blockId do leitor -> blockId do driver que o alimenta.
    std::unordered_map<std::string, std::string> tunnelNetSourceByReader;
    // Componentes que compartilham rede de túnel, para propagar rate/política de loop junto.
    std::unordered_map<uint32_t, std::vector<uint32_t>> tunnelNetPeers;
    for (const auto& [name, indices] : relayTunnelsByName) {
        if (indices.size() < 2) continue;
        for (uint32_t index : indices)
            for (uint32_t peer : indices)
                if (peer != index) tunnelNetPeers[index].push_back(peer);
        std::vector<uint32_t> drivers;
        for (uint32_t index : indices) {
            const std::string blockId = relaySignalBlockIdOf(index);
            if (!blockId.empty() && wiredInputTargets.count(blockId) != 0) drivers.push_back(index);
        }
        if (drivers.size() != 1) continue;
        const std::string driverBlockId = relaySignalBlockIdOf(drivers.front());
        for (uint32_t index : indices) {
            if (index == drivers.front()) continue;
            const std::string readerBlockId = relaySignalBlockIdOf(index);
            if (!readerBlockId.empty()) tunnelNetSourceByReader.emplace(readerBlockId, driverBlockId);
        }
    }

    // Um SignalTunnel ainda solto no canvas nao tem efeito no grafo. Materializa-lo como
    // ExternalInput criaria um evento a cada 1 ns sem nenhuma simulacao util.
    std::unordered_set<uint32_t> activeSignalTunnels = wiredSignalComponents;
    for (const auto& [name, indices] : relayTunnelsByName) {
        const bool groupIsWired = std::any_of(indices.begin(), indices.end(),
            [&](uint32_t index) { return wiredSignalComponents.count(index) != 0; });
        if (groupIsWired) activeSignalTunnels.insert(indices.begin(), indices.end());
    }

    // Malha de controle é, por definição, um loop algébrico: `SignalCompiler` só aceita um SCC se
    // TODO bloco dele declarar FixedPoint E compartilhar o mesmo RateGroup. Num `.lssubcircuit`
    // TDPS o caminho de realimentação passa por relays de túnel (ver `isRelayTunnelTypeId`), que por
    // default nascem no rate genérico (1ns) e sem política -- então o rate/política do bloco de
    // controle vizinho é propagado por esses relays (só por eles: nenhum produtor/consumidor real,
    // como HART, tem seu rate alterado por estar perto de um bloco de controle).
    std::unordered_map<uint32_t, uint64_t> controlRateByComponent;
    {
        std::vector<uint32_t> pending;
        for (uint32_t index : m_activeComponentIndices) {
            if (const auto* math = dynamic_cast<const components::SignalMathBlock*>(m_componentInstances[index].get())) {
                controlRateByComponent[index] = math->samplePeriodNs();
                pending.push_back(index);
            }
        }
        while (!pending.empty()) {
            const uint32_t current = pending.back();
            pending.pop_back();
            const uint64_t rate = controlRateByComponent.at(current);
            for (const SignalWireDefinition& wire : m_signalWires) {
                uint32_t neighbor = 0;
                if (wire.sourceComponent == current) neighbor = wire.targetComponent;
                else if (wire.targetComponent == current) neighbor = wire.sourceComponent;
                else continue;
                if (neighbor >= m_componentInstances.size() || !m_componentInstances[neighbor]) continue;
                if (!isRelayTunnelTypeId(m_componentInstances[neighbor]->typeId())) continue;
                if (!controlRateByComponent.emplace(neighbor, rate).second) continue;
                pending.push_back(neighbor);
            }
            // A rede de túnel (mesmo NOME) é continuação do mesmo caminho de realimentação, mas não
            // tem fio que a represente -- sem propagar por ela, os dois lados do par cairiam em
            // RateGroups diferentes e o `SignalCompiler` recusaria o SCC da malha.
            if (const auto peers = tunnelNetPeers.find(current); peers != tunnelNetPeers.end()) {
                for (uint32_t peer : peers->second) {
                    if (peer >= m_componentInstances.size() || !m_componentInstances[peer]) continue;
                    if (!controlRateByComponent.emplace(peer, rate).second) continue;
                    pending.push_back(peer);
                }
            }
        }
    }

    // Pontes elétricas (sensor de tensão/corrente, fontes e resistor por sinal) trocam valores com
    // o MNA a cada passo aceito; a porta delas não precisa de um bloco de 1 ns quando o outro lado
    // do fio só amostra a cada período (bloco de controle) ou muda por operador (slider, constante,
    // HART). Sem isto, uma ponte ligada a um bloco de 1 ms prendia toda a simulação em passos de
    // 1 ns (estágio de entrada RTD do TT301: 1 ms simulado custava 1 milhão de passos). Fica o
    // menor período entre os vizinhos; sem vizinho conhecido, continua o rate rápido de sempre.
    const auto isElectricalBridge = [](const IComponentModel* component) {
        return dynamic_cast<const components::SignalVoltageSensor*>(component) ||
               dynamic_cast<const components::SignalCurrentSensor*>(component) ||
               dynamic_cast<const components::SignalDigitalInput*>(component) ||
               dynamic_cast<const components::SignalControlledVoltageSource*>(component) ||
               dynamic_cast<const components::SignalControlledCurrentSource*>(component) ||
               dynamic_cast<const components::SignalControlledResistor*>(component) ||
               dynamic_cast<const components::SignalDigitalOutput*>(component);
    };
    std::unordered_map<uint32_t, uint64_t> bridgeRateByComponent;
    for (const SignalWireDefinition& wire : m_signalWires) {
        for (const auto& [bridge, neighbor] : {std::pair{wire.sourceComponent, wire.targetComponent},
                                               std::pair{wire.targetComponent, wire.sourceComponent}}) {
            if (bridge >= m_componentInstances.size() || neighbor >= m_componentInstances.size() ||
                !m_componentInstances[bridge] || !m_componentInstances[neighbor] ||
                !isElectricalBridge(m_componentInstances[bridge].get()))
                continue;
            const IComponentModel* other = m_componentInstances[neighbor].get();
            std::optional<uint64_t> rate;
            if (const auto control = controlRateByComponent.find(neighbor); control != controlRateByComponent.end())
                rate = control->second;
            else if (dynamic_cast<const components::ManualSignalSlider*>(other) ||
                     dynamic_cast<const components::SignalConstant*>(other) ||
                     dynamic_cast<const protocols::HartCommunicationComponent*>(other))
                rate = 1'000'000ull;
            if (!rate || *rate == 0) continue;
            const auto [it, inserted] = bridgeRateByComponent.emplace(bridge, *rate);
            if (!inserted) it->second = std::min(it->second, *rate);
        }
    }

    // ---- Biblioteca de blocos equivalente ao Simulink (`sl.*`, docs/66 §4.1/§4.4) ----------------
    // Larguras de sinal e tempos de amostragem HERDADOS são resolvidos aqui, antes dos relays: cada
    // bloco recebe as larguras/taxas dos produtores a montante (atravessando túneis de sinal, inclusive
    // redes de túneis de mesmo nome) até um ponto fixo. Relays que tocam um bloco da biblioteca usam a
    // largura/taxa resolvida; relay de tempo contínuo vira kernel de passagem dentro da partição
    // contínua acoplada (um Probe discreto seguraria o valor entre os estágios do integrador).
    using components::blocks::DeclaredRate;
    struct LibraryInfo {
        const components::blocks::LibraryBlock* block = nullptr;
        components::blocks::BlockResolution resolution;
        std::vector<std::string> inputs;
        std::vector<std::string> outputs;
        std::vector<uint16_t> outputWidths;
        DeclaredRate declared;
        DeclaredRate rate;
    };
    std::unordered_map<uint32_t, LibraryInfo> libraryInfo;
    m_libraryResolutions.clear();
    for (uint32_t index : m_activeComponentIndices) {
        const auto* block = dynamic_cast<const components::blocks::LibraryBlock*>(m_componentInstances[index].get());
        if (!block) continue;
        LibraryInfo info;
        info.block = block;
        info.inputs = block->inputPortIds();
        info.outputs = block->outputPortIds();
        info.declared = block->declaredRate(&m_modelWorkspace);
        info.rate = info.declared;
        if (info.rate.kind == DeclaredRate::Kind::Inherited) info.rate.kind = DeclaredRate::Kind::Constant;
        info.resolution.workspace = &m_modelWorkspace;
        info.resolution.maxStepNs = std::max<uint64_t>(1, m_transientSettings.maximumStepNs);
        info.resolution.inputWidths.assign(info.inputs.size(), 1);
        info.outputWidths.assign(info.outputs.size(), 1);
        libraryInfo.emplace(index, std::move(info));
    }
    const auto toSignalRate = [](const DeclaredRate& rate) -> simulation::SignalRate {
        switch (rate.kind) {
        case DeclaredRate::Kind::Continuous: return {0, 0, 0};
        case DeclaredRate::Kind::Discrete: return {rate.periodNs, rate.offsetNs, 0};
        default: return {simulation::kConstantSamplePeriodNs, 0, 0};
        }
    };
    struct Endpoint { uint32_t component; std::string port; };
    std::map<std::pair<uint32_t, std::string>, Endpoint> sourceOf;
    std::map<uint32_t, std::vector<Endpoint>> targetsOf;
    for (const SignalWireDefinition& wire : m_signalWires) {
        if (!findSignalPortUnlocked(wire.sourceComponent, wire.sourcePort) || !findSignalPortUnlocked(wire.targetComponent, wire.targetPort)) continue;
        sourceOf[{wire.targetComponent, wire.targetPort}] = {wire.sourceComponent, wire.sourcePort};
        targetsOf[wire.sourceComponent].push_back({wire.targetComponent, wire.targetPort});
    }
    const auto isTunnelComponent = [&](uint32_t component) {
        return component < m_componentInstances.size() && m_componentInstances[component] &&
               isRelayTunnelTypeId(m_componentInstances[component]->typeId());
    };
    // Produtor real de uma entrada, atravessando túneis (fio direto no túnel ou rede de mesmo nome).
    std::function<std::optional<Endpoint>(uint32_t, const std::string&, int)> producerOf =
        [&](uint32_t component, const std::string& port, int depth) -> std::optional<Endpoint> {
        if (depth > 32) return std::nullopt;
        const auto it = sourceOf.find({component, port});
        if (it == sourceOf.end()) {
            if (!isTunnelComponent(component)) return std::nullopt;
            if (const auto peers = tunnelNetPeers.find(component); peers != tunnelNetPeers.end())
                for (uint32_t peer : peers->second) {
                    const auto peerPorts = m_componentInstances[peer]->signalPorts();
                    if (peerPorts.empty()) continue;
                    if (sourceOf.count({peer, peerPorts.front().id}))
                        if (auto found = producerOf(peer, peerPorts.front().id, depth + 1)) return found;
                }
            return std::nullopt;
        }
        const Endpoint source = it->second;
        if (!isTunnelComponent(source.component)) return source;
        return producerOf(source.component, source.port, depth + 1);
    };
    const auto producerRate = [&](const Endpoint& producer) -> std::optional<DeclaredRate> {
        if (const auto it = libraryInfo.find(producer.component); it != libraryInfo.end()) return it->second.rate;
        const IComponentModel* other = m_componentInstances[producer.component].get();
        DeclaredRate rate;
        if (const auto* math = dynamic_cast<const components::SignalMathBlock*>(other)) {
            rate.kind = DeclaredRate::Kind::Discrete;
            rate.periodNs = math->samplePeriodNs();
            return rate;
        }
        if (isElectricalBridge(other)) { rate.kind = DeclaredRate::Kind::Continuous; return rate; }
        rate.kind = DeclaredRate::Kind::Discrete;
        rate.periodNs = 1'000'000ull;
        return rate;
    };
    const auto producerWidth = [&](const Endpoint& producer) -> uint16_t {
        const auto it = libraryInfo.find(producer.component);
        if (it == libraryInfo.end()) return 1;
        const auto& outputs = it->second.outputs;
        const auto position = std::find(outputs.begin(), outputs.end(), producer.port);
        if (position == outputs.end()) return 1;
        const size_t port = static_cast<size_t>(position - outputs.begin());
        return port < it->second.outputWidths.size() ? it->second.outputWidths[port] : 1;
    };
    const auto combineInherited = [&](const LibraryInfo& info, uint32_t index) {
        DeclaredRate result;
        result.kind = DeclaredRate::Kind::Constant;
        for (const std::string& input : info.inputs) {
            const auto producer = producerOf(index, input, 0);
            if (!producer) continue;
            const auto rate = producerRate(*producer);
            if (!rate || rate->kind == DeclaredRate::Kind::Constant || rate->kind == DeclaredRate::Kind::Inherited) continue;
            if (rate->kind == DeclaredRate::Kind::Continuous) { result = *rate; break; }
            if (result.kind != DeclaredRate::Kind::Discrete || rate->periodNs < result.periodNs) result = *rate;
        }
        return result;
    };
    // Ponto fixo de larguras e taxas; erros de largura só valem na passada final (antes da
    // propagação terminar uma largura provisória pode não fechar).
    for (int pass = 0; pass <= 32; ++pass) {
        const bool final = pass == 32;
        bool changed = false;
        for (auto& [index, info] : libraryInfo) {
            for (size_t i = 0; i < info.inputs.size(); ++i) {
                const auto producer = producerOf(index, info.inputs[i], 0);
                const uint16_t width = producer ? producerWidth(*producer) : 1;
                if (info.resolution.inputWidths[i] != width) { info.resolution.inputWidths[i] = width; changed = true; }
            }
            if (info.declared.kind == DeclaredRate::Kind::Inherited) {
                const DeclaredRate rate = combineInherited(info, index);
                if (rate.kind != info.rate.kind || rate.periodNs != info.rate.periodNs || rate.offsetNs != info.rate.offsetNs) {
                    info.rate = rate;
                    changed = true;
                }
            }
            info.resolution.rate = toSignalRate(info.rate);
            try {
                std::vector<uint16_t> widths = info.block->outputWidths(info.resolution, index);
                if (widths != info.outputWidths) { info.outputWidths = std::move(widths); changed = true; }
            } catch (const std::invalid_argument&) {
                if (final) throw;
            }
        }
        if (!changed && !final) pass = 31;
    }
    struct RelayOverride { uint16_t width; simulation::SignalRate rate; };
    std::unordered_map<std::string, RelayOverride> libraryRelays;
    for (const auto& [index, info] : libraryInfo)
        for (size_t i = 0; i < info.inputs.size(); ++i)
            libraryRelays[signalPortBlockId(index, info.inputs[i])] = {info.resolution.inputWidths[i], info.resolution.rate};
    for (uint32_t index : m_activeComponentIndices) {
        if (libraryInfo.count(index) || !m_componentInstances[index]) continue;
        const bool tunnel = isTunnelComponent(index);
        for (const SignalPortDescriptor& port : m_componentInstances[index]->signalPorts()) {
            if (!tunnel && port.direction != SignalPortDirection::Input) continue;
            const std::string relay = signalPortBlockId(index, port.id);
            if (const auto producer = producerOf(index, port.id, 0); producer && libraryInfo.count(producer->component)) {
                libraryRelays[relay] = {producerWidth(*producer), toSignalRate(libraryInfo.at(producer->component).rate)};
                continue;
            }
            if (!tunnel) continue;
            // Túnel alimentado por quem não é da biblioteca, lido por bloco da biblioteca: taxa do leitor.
            std::vector<uint32_t> net{index};
            if (const auto peers = tunnelNetPeers.find(index); peers != tunnelNetPeers.end()) net.insert(net.end(), peers->second.begin(), peers->second.end());
            std::optional<DeclaredRate> consumerRate;
            for (uint32_t member : net)
                for (const Endpoint& target : targetsOf[member]) {
                    const auto it = libraryInfo.find(target.component);
                    if (it == libraryInfo.end()) continue;
                    const DeclaredRate& rate = it->second.rate;
                    if (!consumerRate || rate.kind == DeclaredRate::Kind::Continuous ||
                        (consumerRate->kind == DeclaredRate::Kind::Discrete && rate.kind == DeclaredRate::Kind::Discrete && rate.periodNs < consumerRate->periodNs))
                        consumerRate = rate;
                }
            if (consumerRate) libraryRelays[relay] = {1, toSignalRate(*consumerRate)};
        }
    }

    for (uint32_t index : m_activeComponentIndices) {
        IComponentModel* component = m_componentInstances[index].get();
        if (isRelayTunnelTypeId(component->typeId()) && activeSignalTunnels.count(index) == 0)
            continue;
        const auto* mathBlock = dynamic_cast<const components::SignalMathBlock*>(component);
        const auto* libraryBlock = dynamic_cast<const components::blocks::LibraryBlock*>(component);
        const auto bridgeRate = bridgeRateByComponent.find(index);
        for (const SignalPortDescriptor& port : component->signalPorts()) {
            // A porta de SAÍDA de um bloco de controle não vira relay: quem publica
            // `signalPortBlockId(index, "out")` é o próprio bloco de cálculo (ver `computeGraph`),
            // então o consumidor externo lê o resultado, não uma cópia com um passo de atraso.
            if ((mathBlock || libraryBlock) && port.direction == SignalPortDirection::Output) continue;
            const std::string blockId = signalPortBlockId(index, port.id);
            if (!ids.insert(blockId).second)
                throw std::invalid_argument("Signal Graph: id de bloco colide com porta genérica: " + blockId);
            simulation::SignalBlockDefinition block;
            block.id = blockId;
            const simulation::SignalScalarType scalar = port.kind == SignalValueKind::Digital
                ? simulation::SignalScalarType::Bool
                : port.kind == SignalValueKind::Unsigned ? simulation::SignalScalarType::Int64
                                                        : simulation::SignalScalarType::Real;
            block.output = {"out", {scalar, 1}, port.unit};
            // Process transmitters and their manual pressure sources change on
            // operator/property updates, not at nanosecond frequency. A 1 ns
            // Probe rate kept the whole LD301 circuit at <0.01% real time.
            // Other signal ports retain their existing fast rate.
            const auto* pythonBlock = dynamic_cast<const python::PythonProgramBlock*>(component);
            const bool processSignal = dynamic_cast<const components::ManualSignalSlider*>(component) != nullptr ||
                                       dynamic_cast<const components::SignalConstant*>(component) != nullptr ||
                                       dynamic_cast<const protocols::HartCommunicationComponent*>(component) != nullptr;
            block.rate = {pythonBlock ? pythonBlock->periodNs() : processSignal ? 1'000'000ull
                : bridgeRate != bridgeRateByComponent.end() ? bridgeRate->second : 1ull, 0, 0};
            // Túnel de sinal (`connectors.signal_tunnel`):
            // sua declared `direction` só descreve o papel de FRONTEIRA (quem de fora pode dirigi-lo),
            // nunca decide sozinha se o BLOCO precisa de um `"in"` -- é `wiredInputTargets` (o fato de
            // ALGUÉM, dentro ou fora do subcircuito, já apontar um fio pra ele) que decide isso pra um
            // tunnel. Pra qualquer componente NORMAL (produtor/consumidor real, nunca um relay), a
            // regra continua a original: só um Input DECLARADO vira Probe.
            const bool isRelayTunnel = isRelayTunnelTypeId(component->typeId());
            const auto netSource = tunnelNetSourceByReader.find(blockId);
            const bool readsTunnelNet = netSource != tunnelNetSourceByReader.end();
            const bool isWiredInput = readsTunnelNet ||
                                      (wiredInputTargets.count(blockId) != 0 &&
                                       (isRelayTunnel || port.direction == SignalPortDirection::Input));
            if (readsTunnelNet) {
                result.connections.push_back({netSource->second, "out", blockId, "in", false});
            }
            if (isWiredInput) {
                block.kind = simulation::SignalBlockKind::Probe;
                block.inputs.push_back({"in", {scalar, 1}, port.unit});
            } else {
                block.kind = simulation::SignalBlockKind::ExternalInput;
                if (scalar == simulation::SignalScalarType::Real) {
                    const auto* slider = dynamic_cast<const components::ManualSignalSlider*>(component);
                    const auto* constant = dynamic_cast<const components::SignalConstant*>(component);
                    double initial = slider ? slider->value() : constant ? constant->value() : 0.0;
                    if (pythonBlock) {
                        const auto& configuredPorts = port.direction == SignalPortDirection::Input ? pythonBlock->inputs() : pythonBlock->outputs();
                        const auto found = std::find_if(configuredPorts.begin(), configuredPorts.end(), [&](const auto& item) { return item.name == port.id; });
                        if (found != configuredPorts.end()) if (const auto* value = std::get_if<double>(&found->initialValue)) initial = *value;
                    }
                    block.realParameters = {initial};
                }
                else if (scalar == simulation::SignalScalarType::Bool) {
                    bool initial = false;
                    if (pythonBlock) {
                        const auto& configuredPorts = port.direction == SignalPortDirection::Input ? pythonBlock->inputs() : pythonBlock->outputs();
                        const auto found = std::find_if(configuredPorts.begin(), configuredPorts.end(), [&](const auto& item) { return item.name == port.id; });
                        if (found != configuredPorts.end()) if (const auto* value = std::get_if<bool>(&found->initialValue)) initial = *value;
                    }
                    block.boolParameters = {static_cast<uint8_t>(initial)};
                } else {
                    int64_t initial = 0;
                    if (pythonBlock) {
                        const auto& configuredPorts = port.direction == SignalPortDirection::Input ? pythonBlock->inputs() : pythonBlock->outputs();
                        const auto found = std::find_if(configuredPorts.begin(), configuredPorts.end(), [&](const auto& item) { return item.name == port.id; });
                        if (found != configuredPorts.end()) if (const auto* value = std::get_if<int64_t>(&found->initialValue)) initial = *value;
                    }
                    block.intParameters = {initial};
                }
            }
            if (const auto controlRate = controlRateByComponent.find(index); controlRate != controlRateByComponent.end()) {
                block.rate = {controlRate->second, 0, 0};
                block.loopPolicy = simulation::AlgebraicLoopPolicy::FixedPoint;
                block.maxIterations = 16;
            }
            if (const auto library = libraryRelays.find(blockId); library != libraryRelays.end() && scalar == simulation::SignalScalarType::Real) {
                const uint16_t width = library->second.width;
                block.output.type.width = width;
                block.loopPolicy = simulation::AlgebraicLoopPolicy::FixedPoint;
                block.maxIterations = 50;
                block.tolerance = 1e-12;
                if (block.kind == simulation::SignalBlockKind::Probe) {
                    block.inputs.front().type.width = width;
                    block.rate = library->second.rate;
                    if (block.rate.continuous()) {
                        block.kind = simulation::SignalBlockKind::Kernel;
                        block.kernel = "passthrough";
                    }
                } else {
                    // ExternalInput (entrada solta): passivo, valor fixo; a taxa só precisa ser válida.
                    block.rate = {simulation::kConstantSamplePeriodNs, 0, 0};
                    if (block.realParameters.size() == 1 && width > 1) block.realParameters.assign(width, block.realParameters.front());
                }
            }
            result.blocks.push_back(std::move(block));
        }
        if (libraryBlock) {
            m_libraryResolutions[index] = libraryInfo.at(index).resolution;
            simulation::SignalGraphDefinition compute = libraryBlock->computeGraph(index, libraryInfo.at(index).resolution);
            for (simulation::SignalBlockDefinition& block : compute.blocks) {
                if (!ids.insert(block.id).second)
                    throw std::invalid_argument("Signal Graph: id de bloco da biblioteca duplicado: " + block.id);
                result.blocks.push_back(std::move(block));
            }
            for (simulation::SignalConnectionDefinition& connection : compute.connections) result.connections.push_back(std::move(connection));
            continue;
        }
        if (!mathBlock) continue;
        // Os blocos de cálculo da instância entram no MESMO grafo de todo o resto -- é isso que faz
        // uma malha fechar tanto dentro de um `.lssubcircuit` quanto montada bloco a bloco no
        // canvas, sem nenhuma fronteira de compilação própria (ADR-0008).
        simulation::SignalGraphDefinition compute = mathBlock->computeGraph(index);
        for (simulation::SignalBlockDefinition& block : compute.blocks) {
            if (!ids.insert(block.id).second)
                throw std::invalid_argument("Signal Graph: id de bloco de controle duplicado: " + block.id);
            result.blocks.push_back(std::move(block));
        }
        for (simulation::SignalConnectionDefinition& connection : compute.connections)
            result.connections.push_back(std::move(connection));
    }
    // `m_signalWires` é autoria genérica (Visual/DSL, ver `connectSignalWireUnlocked`) -- nunca
    // específica de HART. Um endpoint que não resolve mais (componente/porta removido desde que o
    // fio foi criado) é ignorado aqui em vez de lançar: a topologia compilada nunca contém uma
    // conexão inválida, sem exigir que toda edição que afete contagem de portas escaneie
    // proativamente `m_signalWires`.
    for (const SignalWireDefinition& wire : m_signalWires) {
        const std::optional<SignalPortDescriptor> sourcePort = findSignalPortUnlocked(wire.sourceComponent, wire.sourcePort);
        const std::optional<SignalPortDescriptor> targetPort = findSignalPortUnlocked(wire.targetComponent, wire.targetPort);
        if (!sourcePort || !targetPort) continue;
        simulation::SignalConnectionDefinition connection;
        connection.sourceBlock = signalPortBlockId(wire.sourceComponent, wire.sourcePort);
        connection.sourcePort = "out";
        connection.targetBlock = signalPortBlockId(wire.targetComponent, wire.targetPort);
        connection.targetPort = "in";
        result.connections.push_back(std::move(connection));
    }
    return result;
}

std::optional<std::vector<uint8_t>> SimulationSession::hartTransact(uint32_t componentIndex,
                                                                     std::span<const uint8_t> request) {
    std::vector<uint8_t> copy(request.begin(), request.end());
    return runViaCommandQueue([componentIndex, request = std::move(copy)](SimulationSession& self)
        -> std::optional<std::vector<uint8_t>> {
        if (componentIndex >= self.m_componentInstances.size() || !self.m_componentInstances[componentIndex]) return std::nullopt;
        auto* component = dynamic_cast<protocols::HartCommunicationComponent*>(self.m_componentInstances[componentIndex].get());
        if (!component) return std::nullopt;
        self.sampleHartInputsFromSignalUnlocked();
        protocols::HartResponseBuilder response(272);
        if (!component->transact(request, response)) return std::nullopt;
        return std::vector<uint8_t>(response.bytes().begin(), response.bytes().end());
    });
}

void SimulationSession::sampleSignalMathOutputsUnlocked(const std::vector<uint32_t>& componentIndices) {
    for (uint32_t index : componentIndices) {
        if (index >= m_componentInstances.size() || !m_componentInstances[index]) continue;
        if (auto* library = dynamic_cast<components::blocks::LibraryBlock*>(m_componentInstances[index].get())) {
            try {
                const std::string port = library->readoutPort();
                if (!port.empty()) library->setLastOutput(m_runtimeState.signals.real(m_runtimeState.signals.output(signalPortBlockId(index, port))));
            } catch (...) {
            }
            continue;
        }
        auto* block = dynamic_cast<components::SignalMathBlock*>(m_componentInstances[index].get());
        if (!block) continue;
        try {
            // `signalPortBlockId(index, "out")` é publicado pelo PRÓPRIO bloco de cálculo (ver
            // `SignalMathBlock::computeGraph`), então este é o resultado real do passo, não um relay
            // com um passo de atraso.
            block->setLastOutput(m_runtimeState.signals.real(m_runtimeState.signals.output(signalPortBlockId(index, "out"))));
        } catch (...) {
            // Plano ainda não compilado/bloco fora do grafo: mantém a última leitura publicada em vez
            // de derrubar a captura de telemetria dos demais componentes.
        }
    }
}

const SimulationSession::BridgeCache& SimulationSession::bridgeCacheUnlocked() {
    if (m_bridgeCache.planGeneration == m_runtimeState.planGeneration &&
        m_bridgeCache.topologyRevision == m_bridgeTopologyRevision) return m_bridgeCache;
    m_bridgeCache.planGeneration = m_runtimeState.planGeneration;
    m_bridgeCache.topologyRevision = m_bridgeTopologyRevision;
    m_bridgeCache.hartIndices.clear();
    m_bridgeCache.hartWiredInputs.clear();
    m_bridgeCache.sensorIndices.clear();
    m_bridgeCache.actuatorIndices.clear();
    m_bridgeCache.solutionObserverIndices.clear();
    for (uint32_t index : m_activeComponentIndices) {
        IComponentModel* component = index < m_componentInstances.size() ? m_componentInstances[index].get() : nullptr;
        if (!component) continue;
        if (component->observesSolution()) m_bridgeCache.solutionObserverIndices.push_back(index);
        if (dynamic_cast<protocols::HartCommunicationComponent*>(component)) {
            m_bridgeCache.hartIndices.push_back(index);
            std::vector<std::string>& wired = m_bridgeCache.hartWiredInputs.emplace_back();
            for (const SignalWireDefinition& wire : m_signalWires)
                if (wire.targetComponent == index) wired.push_back(wire.targetPort);
        }
        if ((dynamic_cast<const components::SignalVoltageSensor*>(component) ||
             dynamic_cast<const components::SignalCurrentSensor*>(component) ||
             dynamic_cast<const components::SignalDigitalInput*>(component)) &&
            hasGenericSignalWireUnlocked(index, "value", false))
            m_bridgeCache.sensorIndices.push_back(index);
        if ((dynamic_cast<components::SignalControlledVoltageSource*>(component) ||
             dynamic_cast<components::SignalControlledCurrentSource*>(component) ||
             dynamic_cast<components::SignalControlledResistor*>(component) ||
             dynamic_cast<components::SignalDigitalOutput*>(component)) &&
            hasGenericSignalWireUnlocked(index, "command", true))
            m_bridgeCache.actuatorIndices.push_back(index);
    }
    return m_bridgeCache;
}

void SimulationSession::sampleHartInputsFromSignalUnlocked() {
    const BridgeCache& cache = bridgeCacheUnlocked();
    for (size_t entry = 0; entry < cache.hartIndices.size(); ++entry) {
        const uint32_t index = cache.hartIndices[entry];
        auto* hart = dynamic_cast<protocols::HartCommunicationComponent*>(m_componentInstances[index].get());
        if (!hart) continue;
        const std::vector<std::string>& wired = cache.hartWiredInputs[entry];
        if (wired.empty()) continue;
        const std::vector<SignalPortDescriptor>& ports = hart->cachedSignalPorts();
        const std::vector<std::string>& blockIds = hart->cachedSignalBlockIds();
        for (size_t p = 0; p < ports.size(); ++p) {
            const SignalPortDescriptor& port = ports[p];
            if (port.direction != SignalPortDirection::Input) continue;
            // Same rule as the electrical actuators below: only a port a real wire drives. An
            // unwired input's auto-generated relay reads 0 and used to overwrite, on every stable
            // step, the PV the device holds (set by its owner or by HART), e.g. 3.8 mA forever.
            if (std::find(wired.begin(), wired.end(), port.id) == wired.end()) continue;
            try {
                const auto slot = m_runtimeState.signals.output(blockIds[p]);
                const double value = port.kind == SignalValueKind::Digital
                    ? (m_runtimeState.signals.boolean(slot) ? 1.0 : 0.0)
                    : m_runtimeState.signals.real(slot);
                hart->setSignalInput(port.id, value);
            } catch (...) { }
        }
    }
}

void SimulationSession::publishHartOutputsToSignalUnlocked() {
    for (uint32_t index : bridgeCacheUnlocked().hartIndices) {
        auto* hart = dynamic_cast<protocols::HartCommunicationComponent*>(m_componentInstances[index].get());
        if (!hart) continue;
        const std::vector<SignalPortDescriptor>& ports = hart->cachedSignalPorts();
        const std::vector<std::string>& blockIds = hart->cachedSignalBlockIds();
        for (size_t p = 0; p < ports.size(); ++p) {
            const SignalPortDescriptor& port = ports[p];
            if (port.direction != SignalPortDirection::Output) continue;
            const auto value = hart->signalOutput(port.id);
            if (!value) continue;
            try {
                if (port.kind == SignalValueKind::Digital)
                    m_runtimeState.signals.setExternalBool(blockIds[p], *value != 0.0);
                else
                    m_runtimeState.signals.setExternalReal(blockIds[p], *value);
            }
            catch (...) { }
        }
    }
}

bool SimulationSession::hasGenericSignalWireUnlocked(uint32_t component, const std::string& portId, bool asTarget) const {
    for (const SignalWireDefinition& wire : m_signalWires) {
        if (asTarget ? (wire.targetComponent == component && wire.targetPort == portId)
                     : (wire.sourceComponent == component && wire.sourcePort == portId))
            return true;
    }
    return false;
}

void SimulationSession::publishElectricalBridgeSensorsToSignalUnlocked() {
    // Só publica quem tem de fato um fio comum saindo de "value" -- caso contrário nada lê esse
    // relay mesmo (a autoria antiga por `setElectricalSignalBridges`/binding nunca usa este id, ver
    // `hasGenericSignalWireUnlocked`), então não há necessidade nem risco em pular.
    for (uint32_t index : bridgeCacheUnlocked().sensorIndices) {
        IComponentModel* component = m_componentInstances[index].get();
        try {
            if (auto* sensor = dynamic_cast<const components::SignalVoltageSensor*>(component)) {
                m_runtimeState.signals.setExternalReal(signalPortBlockId(index, "value"), sensor->measuredValue());
            } else if (auto* current = dynamic_cast<const components::SignalCurrentSensor*>(component)) {
                m_runtimeState.signals.setExternalReal(signalPortBlockId(index, "value"), current->measuredValue());
            } else if (auto* digital = dynamic_cast<const components::SignalDigitalInput*>(component)) {
                m_runtimeState.signals.setExternalBool(signalPortBlockId(index, "value"), digital->measuredValue());
            }
        } catch (...) { }
    }
}

void SimulationSession::sampleElectricalBridgeActuatorsFromSignalUnlocked() {
    const auto realCommandOr = [this](uint32_t index, double fallback) -> double {
        try {
            return m_runtimeState.signals.real(m_runtimeState.signals.output(signalPortBlockId(index, "command")));
        } catch (...) { return fallback; }
    };
    const auto boolCommandOr = [this](uint32_t index, bool fallback) -> bool {
        try {
            return m_runtimeState.signals.boolean(m_runtimeState.signals.output(signalPortBlockId(index, "command")));
        } catch (...) { return fallback; }
    };
    for (uint32_t index : bridgeCacheUnlocked().actuatorIndices) {
        // CRÍTICO: só age em quem tem um fio comum de verdade dirigindo "command" -- sem isto, este
        // hook lê o relay AUTO-GERADO (`ExternalInput` default 0.0 pra todo `signalPorts()`
        // declarado, mesmo sem fio nenhum) e SOBRESCREVE o comando de quem ainda usa a autoria
        // antiga (`setElectricalSignalBridges`, ver `SignalBridgeTest.cpp`) -- os dois mecanismos
        // convivem no mesmo componente sem saber um do outro, então cada um só pode tocar quem
        // efetivamente autorou por ELE.
        // (the cache only lists components with such a wire; see bridgeCacheUnlocked()).
        IComponentModel* component = m_componentInstances[index].get();
        bool changed = false;
        if (auto* voltage = dynamic_cast<components::SignalControlledVoltageSource*>(component)) {
            changed = voltage->setCommand(realCommandOr(index, voltage->command()));
        } else if (auto* current = dynamic_cast<components::SignalControlledCurrentSource*>(component)) {
            changed = current->setCommand(realCommandOr(index, current->command()));
        } else if (auto* resistor = dynamic_cast<components::SignalControlledResistor*>(component)) {
            changed = resistor->setCommand(realCommandOr(index, resistor->command()));
        } else if (auto* digital = dynamic_cast<components::SignalDigitalOutput*>(component)) {
            changed = digital->setCommand(boolCommandOr(index, digital->command()));
        }
        if (changed) m_scheduler.dirtySet().insert(index);
    }
}

std::optional<std::string> SimulationSession::setPropertyUnlocked(uint32_t component, const std::string& propertyName,
                                                                  const PropertyValue& value) {
    if (component >= m_componentInstances.size()) {
        return validationError("unknown_property", "propriedade desconhecida: " + propertyName);
    }

    IComponentModel* instance = m_componentInstances[component].get();
    if (!instance) return validationError("unknown_property", "propriedade desconhecida: " + propertyName);

    for (PropertyDescriptor& descriptor : instance->propertyDescriptors()) {
        if (descriptor.name != propertyName) continue;

        const PropertySchema& schema = descriptor.schema;
        if (m_scheduler.isRunning() &&
            (schema.flags & (PropertySchemaAffectsTopology | PropertySchemaAffectsPinCount)) != 0) {
            return validationError("requires_stop", "propriedade estrutural requer simulacao parada: " + propertyName);
        }
        if ((schema.flags & PropertySchemaReadOnly) != 0) {
            return validationError("read_only", "propriedade somente leitura: " + propertyName);
        }
        if (!propertyKindMatches(value, schema.valueKind)) {
            return validationError("type_mismatch", "tipo inválido para propriedade: " + propertyName);
        }
        if (const double* numericValue = std::get_if<double>(&value)) {
            if (schema.minValue && *numericValue < *schema.minValue) {
                return validationError("out_of_range", "valor abaixo do mínimo para propriedade: " + propertyName);
            }
            if (schema.maxValue && *numericValue > *schema.maxValue) {
                return validationError("out_of_range", "valor acima do máximo para propriedade: " + propertyName);
            }
        }
        if (!schema.options.empty()) {
            const bool validOption = std::any_of(schema.options.begin(), schema.options.end(), [&](const PropertyOption& option) {
                if (const std::string* text = std::get_if<std::string>(&value)) return option.value == *text;
                if (const bool* flag = std::get_if<bool>(&value)) return option.value == (*flag ? "true" : "false");
                if (const double* number = std::get_if<double>(&value)) {
                    try { return std::abs(std::stod(option.value) - *number) <= 1e-12; }
                    catch (const std::exception&) { return false; }
                }
                return false;
            });
            if (!validOption) {
                return validationError("invalid_option", "opção inválida para propriedade: " + propertyName);
            }
        }

        std::unordered_map<std::string, std::string> oldFallbackTunnels;
        for (const Pin& pin : instance->pins()) {
            if (const std::optional<std::string> name = instance->fallbackTunnelNameForPin(pin.id)) {
                oldFallbackTunnels.emplace(pin.id, *name);
            }
        }

        const PropertyValue previous = descriptor.get ? descriptor.get() : value;
        descriptor.set(value);
        if (auto* library = dynamic_cast<components::blocks::LibraryBlock*>(instance);
            library && (schema.flags & (PropertySchemaAffectsTopology | PropertySchemaAffectsPinCount)) == 0) {
            if (std::optional<std::string> error = retuneLibraryBlockUnlocked(component, *library)) {
                descriptor.set(previous);
                return error;
            }
        }
        if (auto* slider = dynamic_cast<components::ManualSignalSlider*>(instance);
            slider && (propertyName == "value" || propertyName == "actionMin" || propertyName == "actionMax")) {
            try {
                m_runtimeState.signals.setExternalReal(signalPortBlockId(component, "out"), slider->value());
            } catch (...) { /* Signal plan is not bound until simulation starts. */ }
        }
        // Constante: parâmetro de modelo (densidade, altura...) que muda com a simulação rodando,
        // pelo mesmo caminho do slider -- sem recompilar o plano.
        if (auto* constant = dynamic_cast<components::SignalConstant*>(instance); constant && propertyName == "value") {
            try {
                m_runtimeState.signals.setExternalReal(signalPortBlockId(component, "out"), constant->value());
            } catch (...) { /* Signal plan is not bound until simulation starts. */ }
        }
        // O modo de um instrumento decide se ele aceita bordas reconstruídas (samplesWires).
        if (std::string_view(instance->typeId()).starts_with("meters.")) m_mcuObserversDirty = true;
        if ((schema.flags & PropertySchemaAffectsPinCount) != 0) reregisterPinsIfChanged(component, instance);
        simulation::PlanDomain executionChanges = refreshComponentExecutionLists(component);
        if (std::binary_search(m_signalSubscribers.begin(), m_signalSubscribers.end(), component)) {
            // A lista pode continuar contendo o mesmo observer enquanto suas sources/channels mudam.
            executionChanges = executionChanges | simulation::PlanDomain::Signal;
        }
        // Bug real encontrado 2026-09-15: um `control.*`/`bridges.*`/`logic.adc`|`logic.dac` com
        // `AffectsTopology` (ex: "bias" de um `control.bias`, "vref"/"resolutionBits" de um ADC/DAC)
        // invalidava só `Electrical` -- `SignalMathBlock::computeGraph()` embute o valor NOVO da
        // propriedade dentro do `SignalBlockDefinition`/expressão gerada a cada recompilação, então
        // editar DEPOIS que o Signal Plan já foi compilado uma vez (o caso comum: usuário ajusta um
        // ganho entre duas rodadas) nunca surtia efeito -- o plano velho continuava rodando com o
        // valor antigo até algum OUTRO evento invalidar Signal por acidente. Qualquer componente que
        // participa do Signal Graph (`signalPorts()` não-vazio) precisa recompilar esse domínio
        // também, sempre que uma propriedade sua que afeta topologia/pinos muda.
        if ((schema.flags & (PropertySchemaAffectsTopology | PropertySchemaAffectsPinCount)) != 0 &&
            !instance->signalPorts().empty()) {
            executionChanges = executionChanges | simulation::PlanDomain::Signal;
        }

        bool fallbackTunnelChanged = false;
        for (const Pin& pin : instance->pins()) {
            const std::optional<std::string> name = instance->fallbackTunnelNameForPin(pin.id);
            if (!name) continue;
            const auto old = oldFallbackTunnels.find(pin.id);
            if (old == oldFallbackTunnels.end() || old->second != *name) fallbackTunnelChanged = true;
            m_netlist.setFallbackTunnelName(m_netlist.pinSlotsOf(component).at(pin.id), *name);
        }
        if ((schema.flags & (PropertySchemaAffectsTopology | PropertySchemaAffectsPinCount)) != 0 || fallbackTunnelChanged) {
            m_topologyDirty = true;
            m_topologyReuseSafe = false;
            invalidatePlan(simulation::PlanDomain::Electrical | executionChanges);
        } else if (executionChanges != simulation::PlanDomain::None) {
            invalidatePlan(executionChanges);
        }
        m_scheduler.dirtySet().insert(component); // mutex já pertence ao wrapper setProperty()
        return std::nullopt;
    }

    return validationError("unknown_property", "propriedade desconhecida: " + propertyName);
}

std::vector<std::pair<std::string, std::string>> SimulationSession::setModelWorkspace(const std::vector<ModelVariable>& variables) {
    return runViaCommandQueue([variables](SimulationSession& self) {
        std::vector<std::pair<std::string, std::string>> errors;
        simulation::library::ParamWorkspace next;
        for (const ModelVariable& variable : variables) {
            const bool identifier = !variable.name.empty() && (std::isalpha(static_cast<unsigned char>(variable.name[0])) != 0) &&
                std::all_of(variable.name.begin(), variable.name.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; });
            if (!identifier) {
                errors.emplace_back(variable.name, "nome de variavel invalido (letra seguida de letras, digitos ou _)");
                continue;
            }
            try {
                next.set(variable.name, simulation::library::evaluateParam(variable.expression, &next));
            } catch (const std::exception& error) {
                errors.emplace_back(variable.name, error.what());
            }
        }
        self.m_modelWorkspace = std::move(next);
        if (!self.m_scheduler.isRunning()) {
            self.invalidatePlan(simulation::PlanDomain::Signal);
            return errors;
        }
        for (uint32_t index : self.m_activeComponentIndices) {
            const auto* block = dynamic_cast<const components::blocks::LibraryBlock*>(self.m_componentInstances[index].get());
            if (!block) continue;
            if (const std::optional<std::string> error = self.retuneLibraryBlockUnlocked(index, *block))
                errors.emplace_back(block->typeId(), *error);
        }
        return errors;
    });
}

std::optional<std::string> SimulationSession::retuneLibraryBlockUnlocked(uint32_t component,
                                                                        const components::blocks::LibraryBlock& block) {
    const auto resolution = m_libraryResolutions.find(component);
    // Plano ainda não materializado com este bloco: a próxima compilação já usa o valor novo.
    if (resolution == m_libraryResolutions.end() || !m_runtimeState.signals.graph()) return std::nullopt;
    simulation::SignalGraphDefinition graph;
    try {
        graph = block.computeGraph(component, resolution->second);
    } catch (const std::exception& error) {
        return validationError("invalid_value", error.what());
    }
    std::vector<std::pair<std::string, std::vector<double>>> updates;
    bool reshaped = false;
    for (const simulation::SignalBlockDefinition& definition : graph.blocks) {
        if (definition.kind != simulation::SignalBlockKind::Kernel) continue;
        try {
            const std::span<const double> current = m_runtimeState.signals.kernelParameters(definition.id);
            const std::span<const int64_t> shape = m_runtimeState.signals.kernelIntParameters(definition.id);
            if (current.size() != definition.realParameters.size() ||
                !std::equal(shape.begin(), shape.end(), definition.intParameters.begin(), definition.intParameters.end())) {
                reshaped = true;
                break;
            }
            updates.emplace_back(definition.id, definition.realParameters);
        } catch (const std::exception&) {
            reshaped = true;
            break;
        }
    }
    if (reshaped) {
        if (m_scheduler.isRunning())
            return validationError("requires_stop", "parametro ajustavel mudou a forma do bloco; pare a simulacao para aplicar");
        invalidatePlan(simulation::PlanDomain::Signal);
        return std::nullopt;
    }
    for (const auto& [id, values] : updates) m_runtimeState.signals.setKernelParameters(id, values);
    return std::nullopt;
}

std::optional<PropertySchema> SimulationSession::propertySchemaOf(uint32_t component,
                                                                  const std::string& propertyName) const {
    // Bug real de concorrência corrigido 2026-07-19 (fase 1 do redesign de concorrência, ver
    // .claude/plans/idempotent-floating-cat.md): antes lia `m_componentInstances` sem sincronização
    // NENHUMA, concorrente com a thread do Scheduler dentro de settleStep(). Único chamador
    // (CoreApplication.cpp, handler de "setProperty") só usa o resultado pra decidir se marca
    // `requiresRestart` numa resposta de SUCESSO -- nunca pra validar/rejeitar a escrita (isso já é
    // responsabilidade de `setPropertyUnlocked`, chamado em seguida, com seu próprio lock). Por
    // isso "ocupado agora" pode ser tratado igual a "propriedade não encontrada" com segurança --
    // mesmo princípio já usado por `componentCurrent()` (auxiliar/visual, nunca bloqueia, uma
    // leitura indisponível equivale a "sem valor", sem efeito colateral observável).
    auto result = m_scheduler.trySynchronized([&]() -> std::optional<PropertySchema> {
        if (component >= m_componentInstances.size()) return std::nullopt;
        IComponentModel* instance = m_componentInstances[component].get();
        if (!instance) return std::nullopt;
        for (PropertyDescriptor& descriptor : instance->propertyDescriptors()) {
            if (descriptor.name == propertyName) return descriptor.schema;
        }
        return std::nullopt;
    });
    if (!result) return std::nullopt;
    return *result;
}

std::optional<PropertyValue> SimulationSession::propertyValueOf(uint32_t component,
                                                                  const std::string& propertyName) const {
    return m_scheduler.synchronized([&] { return propertyValueOfUnlocked(component, propertyName); });
}

std::optional<std::optional<PropertyValue>> SimulationSession::tryPropertyValueOf(
    uint32_t component, const std::string& propertyName) const {
    return m_scheduler.trySynchronized([&] {
        return propertyValueOfUnlocked(component, propertyName);
    });
}

std::optional<PropertyValue> SimulationSession::propertyValueOfUnlocked(uint32_t component,
                                                                         const std::string& propertyName) const {
    if (component >= m_componentInstances.size() || !m_componentInstances[component]) return std::nullopt;
    for (PropertyDescriptor& descriptor : m_componentInstances[component]->propertyDescriptors()) {
        if (descriptor.name == propertyName) return descriptor.get();
    }
    return std::nullopt;
}

void SimulationSession::removeComponent(uint32_t componentIndex) {
    runViaCommandQueue([componentIndex](SimulationSession& self) {
        self.removeComponentUnlocked(componentIndex);
    });
}

void SimulationSession::removeComponentUnlocked(uint32_t componentIndex) {
    if (m_scheduler.isRunning()) {
        throw std::runtime_error("removeComponent requer simulacao parada para publicar SimulationPlan");
    }
    IComponentModel* instance = m_componentInstances.at(componentIndex).get();
    if (!instance) return; // já removido, idempotente

    m_instrumentCaptures.closeComponent(componentIndex);

    m_netlist.removeComponent(componentIndex);
    m_componentInstances[componentIndex].reset();
    const simulation::PlanDomain executionChanges = refreshComponentExecutionLists(componentIndex);
    m_mcuPositionTracking.erase(componentIndex);
    m_plcScanScheduledNs.erase(componentIndex);
    ++m_plcScanGeneration[componentIndex]; // invalida qualquer callback de scan ainda no ar pra este componentIndex.
    m_scheduler.dirtySet().remove(componentIndex);
    m_topologyDirty = true;
    m_topologyReuseSafe = false;
    // Poda `m_signalWires` referenciando o componente removido -- sem isso, o fio sobreviveria como
    // referência pendente até `materializeSignalGraphUnlocked` silenciosamente ignorá-lo a cada
    // compilação (correto lá, mas deixar crescer indefinidamente aqui seria um leak de autoria).
    const size_t signalWiresBefore = m_signalWires.size();
    m_mcuCouplingDirty = true;
    ++m_bridgeTopologyRevision;
    m_signalWires.erase(std::remove_if(m_signalWires.begin(), m_signalWires.end(),
                                        [componentIndex](const SignalWireDefinition& wire) {
                                            return wire.sourceComponent == componentIndex ||
                                                   wire.targetComponent == componentIndex;
                                        }),
                         m_signalWires.end());
    const simulation::PlanDomain signalChanges =
        m_signalWires.size() != signalWiresBefore ? simulation::PlanDomain::Signal : simulation::PlanDomain::None;
    invalidatePlan(simulation::PlanDomain::Electrical | executionChanges | signalChanges);
}

void SimulationSession::scheduleNativeSamplingUnlocked(bool prime) {
    if(!m_runtimeState.executionActive)return;
    const uint64_t now=m_scheduler.nowNsUnlocked();
    std::optional<uint64_t> next;
    const auto include=[&](const auto& model) {
        if(model.historyClosed())return;
        const auto stats=model.historyStats();
        const uint64_t interval=std::max<uint64_t>(1,stats.sampleIntervalNs);
        uint64_t candidate=0;
        if(prime && !m_nativeSamplingScheduledNs)candidate=now;
        else if(!stats.bufferedSamples) {
            if(interval>UINT64_MAX-now)return;
            candidate=now+interval;
        } else {
            if(interval>UINT64_MAX-stats.latestNs)return;
            candidate=stats.latestNs+interval;
            if(candidate<=now) {if(now==UINT64_MAX)return;candidate=now+1;}
        }
        if(!next || candidate<*next)next=candidate;
    };
    for(uint32_t index:m_oscilloscopeIndices)
        include(*static_cast<components::Oscope*>(m_componentInstances[index].get()));
    for(uint32_t index:m_logicAnalyzerIndices)
        include(*static_cast<components::LogicAnalyzer*>(m_componentInstances[index].get()));
    for(uint32_t index:m_audioOutIndices) {
        auto& audio=*static_cast<components::AudioOut*>(m_componentInstances[index].get());
        // Stop clears the audio candidate. A retained, unchanged DC circuit has
        // no other dirty work on the next Run: acquire a fresh electrical
        // solution before its first rational sampling deadline is consumed.
        if(prime && !audio.historyClosed() && !audio.historyStats().bufferedSamples)
            m_scheduler.dirtySet().insert(index);
        const auto due=audio.nextSampleNs();
        if(due && (!next || *due<*next))next=due;
    }
    if(next==m_nativeSamplingScheduledNs)return;
    if(!m_nativeSamplingTimer) {
        if(!next)return;
        m_nativeSamplingTimer=simulation::Scheduler::makeTimer([this] {m_nativeSamplingScheduledNs.reset();});
    }
    m_nativeSamplingScheduledNs=next;
    // A real accepted-step boundary, independent of host pacing and retention
    // grants. This passive observation does not impose a new hard MCU input.
    m_scheduler.setTimerUnlocked(m_nativeSamplingTimer,next.value_or(simulation::Scheduler::kTimerOff),
        simulation::LockstepSync::Soft,++m_nativeSamplingVersion);
}

void SimulationSession::scheduleNextSignalBoundaryUnlocked(uint64_t timestampNs) {
    const std::optional<uint64_t> next = m_runtimeState.signals.nextEventNs();
    if (!next || *next <= timestampNs) return;
    if (m_signalBoundaryScheduledNs && *m_signalBoundaryScheduledNs <= *next) return;
    m_signalBoundaryScheduledNs = *next;
    const uint64_t generation = m_signalScheduleGeneration;
    m_scheduler.scheduleEventUnlocked(*next - timestampNs, [this, boundary = *next, generation] {
        if (generation != m_signalScheduleGeneration || m_signalBoundaryScheduledNs != boundary) return;
        m_signalBoundaryScheduledNs.reset();
        m_runtimeState.signals.noteExplicitBoundary(boundary);
    });
}

namespace {

std::string toUpperAscii(const std::string& text) {
    std::string upper = text;
    for (char& c : upper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return upper;
}

/** Formata o valor atual do slot do Signal Engine como texto no formato que `PlcScanSession`
 * espera pra `SCAN <requestId> <timeNs> NOME=valor` (ver `var_set_value` em
 * `PlcVariableCommands.hpp`) -- BOOL vira TRUE/FALSE, os demais tipos (Round 1: todos mapeiam pra
 * Real ou Int64 do Signal Engine, ver `plcIoScalarType` em SimulationPlan.cpp) viram a
 * representação decimal padrão de `std::to_string`. */
std::string plcSignalValueToText(const simulation::PlcIoBinding& binding, const simulation::SignalRuntime& signals) {
    if (!binding.signal) return binding.iecType == "BOOL" ? "FALSE" : "0";
    if (binding.iecType == "BOOL") return signals.boolean(*binding.signal) ? "TRUE" : "FALSE";
    if (binding.iecType == "REAL" || binding.iecType == "LREAL") return std::to_string(signals.real(*binding.signal));
    return std::to_string(signals.integer(*binding.signal));
}

} // namespace

void SimulationSession::scheduleOnePlcScanUnlocked(uint32_t componentIndex, uint64_t fromTimeNs,
                                                    uint64_t fallbackIntervalNs,
                                                    const std::vector<plc::PlcTaskDescriptor>* taskTable) {
    uint64_t nextScanNs = std::numeric_limits<uint64_t>::max();
    if (taskTable && !taskTable->empty()) {
        for (const plc::PlcTaskDescriptor& task : *taskTable) {
            if (task.intervalNs <= 0) continue; // event tasks are dispatched by event support, not by a periodic wakeup.
            const uint64_t period = static_cast<uint64_t>(task.intervalNs);
            if (period == 0 || fromTimeNs > std::numeric_limits<uint64_t>::max() - period) continue;
            const uint64_t due = (fromTimeNs / period + 1) * period;
            nextScanNs = std::min(nextScanNs, due);
        }
    }
    if (nextScanNs == std::numeric_limits<uint64_t>::max()) {
        if (taskTable && !taskTable->empty()) return; // configuração somente por evento: sem polling.
        if (fallbackIntervalNs == 0 || fromTimeNs > std::numeric_limits<uint64_t>::max() - fallbackIntervalNs) return;
        nextScanNs = fromTimeNs + fallbackIntervalNs;
    }
    const uint64_t intervalNs = nextScanNs - fromTimeNs;
    const uint64_t generation = ++m_plcScanGeneration[componentIndex];
    m_plcScanScheduledNs[componentIndex] = nextScanNs;
    m_scheduler.scheduleEventUnlocked(intervalNs, [this, componentIndex, nextScanNs, generation] {
        if (m_plcScanGeneration[componentIndex] != generation) return; // substituido/invalidado.
        const auto pending = m_plcScanScheduledNs.find(componentIndex);
        if (pending == m_plcScanScheduledNs.end() || pending->second != nextScanNs) return; // obsoleto.
        runPlcScanBatchUnlocked(nextScanNs);
    });
}

void SimulationSession::runPlcEventBatchUnlocked(
    uint64_t eventTimeNs, const std::vector<std::pair<uint32_t, std::string>>& activations) {
    struct PendingEvent {
        uint32_t componentIndex;
        const simulation::PlcInstancePlan* plan;
        plc::PlcComponent* component;
        plc::PlcRuntime* runtime;
        plc::PlcScanRequest request;
        std::optional<plc::PlcScanResult> result;
    };
    std::unordered_map<uint32_t, std::vector<std::string>> tasksByComponent;
    for (const auto& [component, task] : activations) tasksByComponent[component].push_back(task);
    std::vector<PendingEvent> pending;
    for (auto& [componentIndex, tasks] : tasksByComponent) {
        const simulation::PlcInstancePlan* plan = nullptr;
        for (const auto& candidate : m_runtimeState.plcInstances) if (candidate.componentIndex == componentIndex) { plan = &candidate; break; }
        if (!plan || !plan->artifact || componentIndex >= m_componentInstances.size() || !m_componentInstances[componentIndex]) continue;
        std::sort(tasks.begin(), tasks.end(), [&](const std::string& a, const std::string& b) {
            const auto taskA = std::find_if(plan->artifact->taskTable.begin(), plan->artifact->taskTable.end(), [&](const auto& item) { return item.name == a; });
            const auto taskB = std::find_if(plan->artifact->taskTable.begin(), plan->artifact->taskTable.end(), [&](const auto& item) { return item.name == b; });
            if (taskA == plan->artifact->taskTable.end() || taskB == plan->artifact->taskTable.end()) return a < b;
            return taskA->priority != taskB->priority ? taskA->priority > taskB->priority : taskA->name < taskB->name;
        });
        tasks.erase(std::unique(tasks.begin(), tasks.end()), tasks.end());
        auto* component = static_cast<plc::PlcComponent*>(m_componentInstances[componentIndex].get());
        auto* runtime = component->runtime();
        if (!runtime) continue;
        plc::PlcScanRequest request;
        request.simulationTimeNs = static_cast<int64_t>(eventTimeNs);
        request.eventTasks = std::move(tasks);
        std::unordered_set<std::string> signalBound;
        for (const auto& binding : plan->ioBindings) if (binding.direction == "input" && !binding.signalBlockId.empty()) {
            signalBound.insert(binding.name); signalBound.insert(binding.ioId);
        }
        component->appendElectricalInputs(request, signalBound);
        for (const auto& binding : plan->ioBindings) if (binding.direction == "input" && !binding.signalBlockId.empty())
            request.inputs[toUpperAscii(binding.name)] = plcSignalValueToText(binding, m_runtimeState.signals);
        pending.push_back({componentIndex, plan, component, runtime, std::move(request), std::nullopt});
    }
    std::sort(pending.begin(), pending.end(), [](const auto& a, const auto& b) { return a.componentIndex < b.componentIndex; });
    for (auto& event : pending) try { event.result = event.runtime->event(event.request); }
    catch (const plc::PlcRuntimeError&) { /* falha isolada à instância */ }
    for (auto& event : pending) {
        if (!event.result) continue;
        bool changed = false;
        for (const auto& binding : event.plan->ioBindings) {
            if (binding.direction != "output" || binding.signalBlockId.empty()) continue;
            auto value = event.result->outputs.find(toUpperAscii(binding.name));
            if (value == event.result->outputs.end()) continue;
            if (binding.iecType == "BOOL") m_runtimeState.signals.setExternalBool(binding.signalBlockId, value->second == "TRUE");
            else m_runtimeState.signals.setExternalReal(binding.signalBlockId, std::stod(value->second));
            changed = true;
        }
        changed = event.component->commitElectricalOutputs(event.result->outputs) || changed;
        if (changed) m_scheduler.dirtySet().insert(event.componentIndex);
    }
    if (!pending.empty()) m_runtimeState.signals.executeUntil(eventTimeNs);
}

void SimulationSession::schedulePlcScansUnlocked(uint64_t timestampNs) {
    for (const simulation::PlcInstancePlan& instance : m_runtimeState.plcInstances) {
        if (!instance.artifact) continue; // sem artefato -- nada a agendar (zero pinos, zero scans).
        if (m_plcScanScheduledNs.count(instance.componentIndex)) continue; // ja tem scan pendente.
        const auto* tasks = instance.artifact ? &instance.artifact->taskTable : nullptr;
        scheduleOnePlcScanUnlocked(instance.componentIndex, timestampNs, instance.taskIntervalNs, tasks);
    }
}

void SimulationSession::schedulePythonScansUnlocked(uint64_t timestampNs) {
    std::unordered_set<uint64_t> periods;
    for (const uint32_t componentIndex : m_pythonComponentIndices) {
        if (componentIndex >= m_componentInstances.size() || !m_componentInstances[componentIndex]) continue;
        const auto* block = dynamic_cast<const python::PythonProgramBlock*>(m_componentInstances[componentIndex].get());
        if (block && block->periodNs() > 0 && !block->source().empty()) periods.insert(block->periodNs());
    }
    for (const uint64_t periodNs : periods) {
        if (m_pythonScanScheduledNs.contains(periodNs) || timestampNs > std::numeric_limits<uint64_t>::max() - periodNs) continue;
        const uint64_t next = (timestampNs / periodNs + 1) * periodNs;
        m_pythonScanScheduledNs[periodNs] = next;
        m_scheduler.scheduleEventUnlocked(next - timestampNs, [this, periodNs, next] {
            const auto scheduled = m_pythonScanScheduledNs.find(periodNs);
            if (scheduled == m_pythonScanScheduledNs.end() || scheduled->second != next) return;
            m_pythonScanScheduledNs.erase(scheduled);
            m_pythonDuePeriods.insert(periodNs);
        });
    }
}

void SimulationSession::runPythonBatchUnlocked(uint64_t timestampNs, uint64_t periodNs) {
    const std::string rateGroupId = "schematic-period-" + std::to_string(periodNs);
    std::vector<python::PythonStep> steps;
    std::vector<python::PythonProgramBlock*> blocks;
    for (const uint32_t componentIndex : m_pythonComponentIndices) {
        if (componentIndex >= m_componentInstances.size() || !m_componentInstances[componentIndex]) continue;
        auto* block = dynamic_cast<python::PythonProgramBlock*>(m_componentInstances[componentIndex].get());
        if (!block || block->periodNs() != periodNs || block->source().empty()) continue;
        python::PythonStep step;
        step.blockId = std::to_string(componentIndex);
        step.dtNs = periodNs;
        for (const auto& port : block->inputs()) {
            try {
                const auto slot = m_runtimeState.signals.output(signalPortBlockId(componentIndex, port.name));
                double value = 0.0;
                if (port.type == python::PythonPortType::Bool) {
                    const bool typed = m_runtimeState.signals.boolean(slot);
                    step.typedInputs.emplace(port.name, typed);
                    value = typed ? 1.0 : 0.0;
                } else if (port.type == python::PythonPortType::Int64) {
                    const int64_t typed = m_runtimeState.signals.integer(slot);
                    step.typedInputs.emplace(port.name, typed);
                    value = static_cast<double>(typed);
                } else {
                    value = m_runtimeState.signals.real(slot);
                    step.typedInputs.emplace(port.name, value);
                }
                step.inputs.emplace(port.name, value);
            } catch (...) {
                step.typedInputs.emplace(port.name, port.initialValue);
                step.inputs.emplace(port.name, std::visit([](const auto& value) { return static_cast<double>(value); }, port.initialValue));
            }
        }
        blocks.push_back(block);
        steps.push_back(std::move(step));
    }
    if (steps.empty()) return;
    try {
        const auto results = m_pythonRuntime.stepBatch(timestampNs, rateGroupId, steps);
        for (size_t i = 0; i < results.size() && i < blocks.size(); ++i) {
            const uint32_t componentIndex = static_cast<uint32_t>(std::stoul(results[i].blockId));
            if (!results[i].error.empty()) {
                // Uma exceção de usuário isola esta instância: o worker mantém suas últimas saídas
                // e outros blocos do mesmo lote continuam avançando. Só timeout/crash do processo
                // atinge a sessão inteira, porque nesse caso não há como confiar na resposta IPC.
                if (m_pythonBlockFaultReported.insert(componentIndex).second) {
                    auto* failedBlock = blocks[i];
                    std::unordered_map<std::string, python::PythonValue> fallbackOutputs;
                    if (failedBlock->failureMode() == "initial" || failedBlock->failureMode() == "zero") {
                        for (const auto& port : failedBlock->outputs()) {
                            python::PythonValue value = port.initialValue;
                            if (failedBlock->failureMode() == "zero") {
                                value = std::visit([](const auto& item) -> python::PythonValue {
                                    using Value = std::decay_t<decltype(item)>;
                                    return Value{};
                                }, port.initialValue);
                            }
                            fallbackOutputs.emplace(port.name, value);
                            const std::string blockId = signalPortBlockId(componentIndex, port.name);
                            if (const auto* boolean = std::get_if<bool>(&value)) m_runtimeState.signals.setExternalBool(blockId, *boolean);
                            else if (const auto* integer = std::get_if<int64_t>(&value)) m_runtimeState.signals.setExternalInt64(blockId, *integer);
                            else if (const auto* real = std::get_if<double>(&value)) m_runtimeState.signals.setExternalReal(blockId, *real);
                        }
                        failedBlock->recordOutputs(fallbackOutputs, timestampNs);
                    }
                    if (m_pythonFaultCallback) {
                        const std::string detail = "Período simulado: " + std::to_string(periodNs) +
                            " ns; bloco Core: " + std::to_string(componentIndex) + "\n" + results[i].error;
                        try { m_pythonFaultCallback(timestampNs, detail); } catch (...) { /* diagnóstico nunca pode derrubar o scheduler */ }
                    }
                }
                continue;
            }
            for (const auto& port : blocks[i]->outputs()) {
                const auto found = results[i].typedOutputs.find(port.name);
                if (found == results[i].typedOutputs.end()) continue;
                const std::string blockId = signalPortBlockId(componentIndex, port.name);
                if (port.type == python::PythonPortType::Bool) {
                    const auto* value = std::get_if<bool>(&found->second);
                    if (value) m_runtimeState.signals.setExternalBool(blockId, *value);
                } else if (port.type == python::PythonPortType::Int64) {
                    if (const auto* value = std::get_if<int64_t>(&found->second)) m_runtimeState.signals.setExternalInt64(blockId, *value);
                } else {
                    if (const auto* value = std::get_if<double>(&found->second); value && std::isfinite(*value))
                        m_runtimeState.signals.setExternalReal(blockId, *value);
                }
            }
            blocks[i]->recordOutputs(results[i].typedOutputs, timestampNs);
        }
    } catch (const std::exception& error) {
        if (m_pythonFaultCallback) {
            std::string message = "Período simulado: " + std::to_string(periodNs) + " ns; blocos Core: ";
            for (size_t i = 0; i < steps.size(); ++i) {
                if (i) message += ", ";
                message += steps[i].blockId;
            }
            message += "\n";
            message += error.what();
            try { m_pythonFaultCallback(timestampNs, message); } catch (...) { /* diagnóstico nunca pode derrubar o scheduler */ }
        }
        std::fprintf(stderr, "[PythonProgramBlock] falha no lote em %llu ns: %s\n",
                     static_cast<unsigned long long>(timestampNs), error.what());
        m_scheduler.pause();
    }
}

void SimulationSession::runPlcScanBatchUnlocked(uint64_t scanTimeNs) {
    struct PendingScan final : simulation::AcceptedStepParticipant {
        uint32_t componentIndex;
        const simulation::PlcInstancePlan* plan;
        plc::PlcComponent* component;
        plc::PlcRuntime* runtime;
        simulation::SignalRuntime* signals;
        simulation::Scheduler* scheduler;
        plc::PlcScanRequest request;
        std::optional<plc::PlcScanResult> result;
        struct StagedSignalOutput {
            const simulation::PlcIoBinding* binding = nullptr;
            bool boolean = false;
            double real = 0.0;
        };
        std::vector<StagedSignalOutput> stagedSignalOutputs;
        std::vector<plc::PlcComponent::PreparedElectricalOutput> stagedElectricalOutputs;
        bool ready = false;
        bool requested = false;
        bool published = false;
        bool publicationFailed = false;
        PendingScan(uint32_t index,const simulation::PlcInstancePlan* instancePlan,
                    plc::PlcComponent* plcComponent,plc::PlcRuntime* plcRuntime,
                    simulation::SignalRuntime* signalRuntime,simulation::Scheduler* ownerScheduler,
                    plc::PlcScanRequest scanRequest)
            :componentIndex(index),plan(instancePlan),component(plcComponent),runtime(plcRuntime),
             signals(signalRuntime),scheduler(ownerScheduler),request(std::move(scanRequest)) {}
        PendingScan(PendingScan&&)=default;
        PendingScan& operator=(PendingScan&&)=default;
        PendingScan(const PendingScan&)=delete;
        PendingScan& operator=(const PendingScan&)=delete;
        void requestAcceptedStep(uint64_t,uint64_t) override {
            if(!ready) return;
            try { runtime->requestScan(request);requested=true; }
            catch(const plc::PlcRuntimeError&) { /* this worker faults independently */ }
        }
        void finishAcceptedStep() override {
            if(!requested) return;
            try { result=runtime->finishScan(); }
            catch(const plc::PlcRuntimeError&) {
                // Keep per-instance failure isolation; other PLC scans still publish.
            }
        }
        void prepareAcceptedStepPublication() override {
            stagedSignalOutputs.clear();
            if(!result || !plan || !signals) return;
            stagedSignalOutputs.reserve(plan->ioBindings.size());
            for(const simulation::PlcIoBinding& binding:plan->ioBindings) {
                if(binding.direction!="output" || binding.signalBlockId.empty()) continue;
                const auto found=result->outputs.find(toUpperAscii(binding.name));
                if(found==result->outputs.end()) continue;
                if(!simulation::SignalCompiler::isExternalInput(signals->graph(),binding.signalBlockId))
                    throw std::logic_error("PLC staged output no longer targets an ExternalInput");
                const auto slot=signals->output(binding.signalBlockId);
                if(binding.iecType=="BOOL") {
                    if(slot.scalar!=simulation::SignalScalarType::Bool)
                        throw std::logic_error("PLC staged BOOL output type changed");
                    stagedSignalOutputs.push_back({&binding,found->second=="TRUE",0.0});
                } else {
                    if(slot.scalar!=simulation::SignalScalarType::Real)
                        throw std::logic_error("PLC staged REAL output type changed");
                    stagedSignalOutputs.push_back({&binding,false,std::stod(found->second)});
                }
            }
            stagedElectricalOutputs=component->prepareElectricalOutputs(result->outputs);
        }
        void publishAcceptedStep() noexcept override {
            if(!result || !signals || !scheduler || !component) {published=true;return;}
            try {
                for(const auto& output:stagedSignalOutputs) {
                    const auto& binding=*output.binding;
                    if(binding.iecType=="BOOL")signals->setExternalBool(binding.signalBlockId,output.boolean);
                    else signals->setExternalReal(binding.signalBlockId,output.real);
                }
                const bool electricalChanged=component->publishElectricalOutputs(stagedElectricalOutputs);
                if(electricalChanged || !stagedSignalOutputs.empty())scheduler->dirtySet().insert(componentIndex);
                published=true;
            } catch (...) { publicationFailed=true; }
        }
        void cancelAcceptedStep() noexcept override {
            if(!requested || !runtime) return;
            try { runtime->forceKill(); } catch(...) {}
            requested=false;
        }
    };

    std::vector<PendingScan> pending;
    for (auto it = m_plcScanScheduledNs.begin(); it != m_plcScanScheduledNs.end();) {
        if (it->second != scanTimeNs) { ++it; continue; }
        const uint32_t componentIndex = it->first;
        it = m_plcScanScheduledNs.erase(it);

        const simulation::PlcInstancePlan* plan = nullptr;
        for (const simulation::PlcInstancePlan& instance : m_runtimeState.plcInstances) {
            if (instance.componentIndex == componentIndex) { plan = &instance; break; }
        }
        if (!plan || !plan->artifact || componentIndex >= m_componentInstances.size() ||
            !m_componentInstances[componentIndex]) continue;
        auto* component = static_cast<plc::PlcComponent*>(m_componentInstances[componentIndex].get());
        plc::PlcRuntime* runtime = component->runtime();
        if (!runtime) continue;

        plc::PlcScanRequest request;
        request.simulationTimeNs = static_cast<int64_t>(scanTimeNs);
        std::unordered_set<std::string> signalBoundInputNames;
        for (const simulation::PlcIoBinding& binding : plan->ioBindings) {
            if (binding.direction == "input" && !binding.signalBlockId.empty()) {
                signalBoundInputNames.insert(binding.name);
                signalBoundInputNames.insert(binding.ioId);
            }
        }
        component->appendElectricalInputs(request, signalBoundInputNames);
        for (const simulation::PlcIoBinding& binding : plan->ioBindings) {
            if (binding.direction != "input" || binding.signalBlockId.empty()) continue;
            request.inputs[toUpperAscii(binding.name)] = plcSignalValueToText(binding, m_runtimeState.signals);
        }
        pending.emplace_back(componentIndex,plan,component,runtime,&m_runtimeState.signals,&m_scheduler,std::move(request));
    }

    std::sort(pending.begin(), pending.end(), [](const PendingScan& a, const PendingScan& b) {
        return a.componentIndex < b.componentIndex;
    });

    // Start all workers before sending any scan, then issue every independent scan before waiting
    // for results. Input images come from one pre-commit signal state; outputs remain unpublished
    // until every due worker has finished evaluating its scan.
    for (PendingScan& scan : pending) {
        try { scan.runtime->ensureStarted(); scan.ready = true; }
        catch (const plc::PlcRuntimeError&) { /* this worker faults independently */ }
    }
    m_scheduler.dirtySet().reserveAdditional(pending.size());
    simulation::executeAcceptedStepParticipants(pending,
        [](PendingScan& scan) { return &scan; },scanTimeNs,scanTimeNs);

    for (PendingScan& scan : pending) {
        if(scan.publicationFailed) {
            std::fprintf(stderr,"[PLC] falha inesperada ao publicar scan aceito em %llu ns; simulacao pausada\n",
                         static_cast<unsigned long long>(scanTimeNs));
            m_scheduler.pause();
            continue;
        }
        if (!scan.published || !scan.result) continue;
        const auto* tasks = scan.plan->artifact ? &scan.plan->artifact->taskTable : nullptr;
        scheduleOnePlcScanUnlocked(scan.componentIndex, scanTimeNs, scan.plan->taskIntervalNs, tasks);
    }
}

bool SimulationSession::isSubcircuitInstance(uint32_t instanceId) const {
    if ((instanceId & kSubcircuitInstanceFlag) == 0) return false;
    return m_subcircuitChildren.count(instanceId & ~kSubcircuitInstanceFlag) > 0;
}

SubcircuitExpansionResult SimulationSession::addSubcircuitInstance(const std::string& typeId) {
    return runViaCommandQueue([typeId](SimulationSession& self) {
        std::vector<std::string> expansionStack;
        return self.expandSubcircuit(typeId, expansionStack);
    });
}

SubcircuitExpansionResult SimulationSession::expandSubcircuit(const std::string& typeId,
                                                                std::vector<std::string>& expansionStack,
                                                                const std::string& instancePropertiesJson) {
    if (m_scheduler.isRunning()) {
        throw std::runtime_error("addSubcircuitInstance requer simulacao parada para publicar SimulationPlan");
    }
    const registry::SubcircuitDefinition* def = m_subcircuits.find(typeId);
    if (!def) throw std::invalid_argument("subcircuito desconhecido: " + typeId);
    if (std::find(expansionStack.begin(), expansionStack.end(), typeId) != expansionStack.end()) {
        throw std::runtime_error("ciclo de dependência de subcircuito detectado envolvendo: " + typeId);
    }
    expansionStack.push_back(typeId);

    const uint32_t rawId = m_nextSubcircuitInstanceId++;
    const uint32_t subcircuitInstanceId = kSubcircuitInstanceFlag | rawId;

    std::unordered_map<std::string, uint32_t> componentIndexByLocalId;
    std::unordered_map<std::string, SubcircuitExpansionResult> nestedExpansionByLocalId;
    std::vector<uint32_t> childComponentIndices;
    std::vector<uint32_t> childSubcircuitIds; // subcircuitos aninhados, pra cascata de remoção
    std::optional<uint32_t> primaryMcuInstanceId;

    // Propriedades por instância de um subsistema aninhado (`@<filho>.<propriedade>`): a instância de
    // nível superior recebe as suas por `setSubcircuitChildProperty` (Extension); uma instância DENTRO
    // de um manifesto só tem este caminho. Sem ele, duas instâncias da mesma definição (ex.: as
    // conversões compostas da biblioteca de blocos, docs/68) ficavam com os parâmetros do modelo.
    std::unordered_map<std::string, registry::ComponentParams> childOverrides;
    for (const auto& [key, value] : paramsFromPropertiesJson(instancePropertiesJson).properties) {
        const size_t dot = key.size() > 1 && key[0] == '@' ? key.find('.', 1) : std::string::npos;
        if (dot == std::string::npos || dot == 1 || dot + 1 == key.size()) continue;
        childOverrides[key.substr(1, dot - 1)].properties[key.substr(dot + 1)] = value;
    }

    try {
    for (const registry::SubcircuitComponentDef& compDef : def->components) {
        if (isSubcircuitType(compDef.typeId)) {
            // `@filho.@neto.prop` na instância de cima chega ao subsistema aninhado como `@neto.prop`.
            std::string nestedProperties = compDef.propertiesJson;
            if (const auto overrides = childOverrides.find(compDef.id); overrides != childOverrides.end()) {
                nlohmann::json merged = nlohmann::json::parse(nestedProperties.empty() ? "{}" : nestedProperties, nullptr, false);
                if (!merged.is_object()) merged = nlohmann::json::object();
                for (const auto& [name, value] : overrides->second.properties) {
                    if (const double* number = std::get_if<double>(&value)) merged[name] = *number;
                    else if (const std::string* text = std::get_if<std::string>(&value)) merged[name] = *text;
                    else if (const bool* flag = std::get_if<bool>(&value)) merged[name] = *flag;
                }
                nestedProperties = merged.dump();
            }
            const SubcircuitExpansionResult nested = expandSubcircuit(compDef.typeId, expansionStack, nestedProperties);
            childSubcircuitIds.push_back(nested.subcircuitInstanceId);
            if (!primaryMcuInstanceId && nested.primaryMcuInstanceId) primaryMcuInstanceId = nested.primaryMcuInstanceId;
            componentIndexByLocalId[compDef.id] = nested.subcircuitInstanceId;
            nestedExpansionByLocalId.emplace(compDef.id, nested);
            continue;
        }
        registry::ComponentParams params = paramsFromPropertiesJson(compDef.propertiesJson);
        if (const auto overrides = childOverrides.find(compDef.id); overrides != childOverrides.end())
            for (const auto& [name, value] : overrides->second.properties) params.properties[name] = value;
        // Subcircuitos armazenam endpoints nos wires, não uma cópia redundante de `pinList` em
        // cada componente. Reconstitui primeiro pelos metadados e completa com todo ID realmente
        // referenciado. Isso preserva IDs semânticos (pin-P1, GPIO23...) sem fallback hardcoded.
        if (const registry::ComponentMetadata* metadata = m_globalCache.metadata().find(compDef.typeId)) {
            params.pinList = metadata->pinSpec ? resolveDynamicPins(*metadata->pinSpec, params.properties)
                                               : metadata->pins;
        }
        const auto appendReferencedPin = [&](const std::string& id) {
            if (id.empty()) return;
            const bool exists = std::any_of(params.pinList.begin(), params.pinList.end(),
                                            [&](const Pin& pin) { return pin.id == id; });
            if (!exists) params.pinList.push_back(Pin{id});
        };
        for (const registry::SubcircuitWireDef& wire : def->wires) {
            if (wire.fromComponentId == compDef.id) appendReferencedPin(wire.fromPinId);
            if (wire.toComponentId == compDef.id) appendReferencedPin(wire.toPinId);
        }
        const uint32_t childIndex = addComponentUnlocked(compDef.typeId, params);
        componentIndexByLocalId[compDef.id] = childIndex;
        childComponentIndices.push_back(childIndex);
        if (!primaryMcuInstanceId && m_mcus.contains(compDef.typeId)) primaryMcuInstanceId = childIndex;

        if (compDef.typeId == "connectors.tunnel") {
            const std::string internalName = tunnelNameFromPropertiesJson(compDef.propertiesJson);
            if (!internalName.empty()) setTunnelNameUnlocked(childIndex, "pin", "", internalName);
        } else if (compDef.typeId == "connectors.signal_tunnel") {
            auto* tunnel = static_cast<components::SignalTunnel*>(m_componentInstances[childIndex].get());
            if (!tunnel->name().empty())
                tunnel->setNamespace(std::to_string(subcircuitInstanceId) + "::");
        }
    }

    const auto resolveEndpoint = [&](const std::string& localId, const std::string& portId) {
        if (const auto nestedIt = nestedExpansionByLocalId.find(localId);
            nestedIt != nestedExpansionByLocalId.end()) {
            // Checa as DUAS fronteiras do subcircuito aninhado -- elétrica e Signal Graph -- nunca
            // fundidas num só mapa (ver doc de `SubcircuitExpansionResult::exposedSignalPins`).
            // Qual delas realmente contém `portId` decide o domínio; `connectWireUnlocked` (chamado
            // logo abaixo com o par resolvido) nunca precisa re-adivinhar isso.
            if (const auto pinIt = nestedIt->second.exposedPins.find(portId); pinIt != nestedIt->second.exposedPins.end())
                return pinIt->second;
            if (const auto signalPinIt = nestedIt->second.exposedSignalPins.find(portId);
                signalPinIt != nestedIt->second.exposedSignalPins.end())
                return signalPinIt->second;
            throw std::runtime_error("subcircuito '" + typeId + "': componente aninhado '" + localId +
                                     "' nao possui portId externo '" + portId + "'");
        }
        const auto componentIt = componentIndexByLocalId.find(localId);
        if (componentIt == componentIndexByLocalId.end()) {
            throw std::runtime_error("subcircuito '" + typeId + "': fio interno referencia componente inexistente: " + localId);
        }
        return SubcircuitExposedPin{componentIt->second, portId};
    };

    for (const registry::SubcircuitWireDef& wireDef : def->wires) {
        const SubcircuitExposedPin from = resolveEndpoint(wireDef.fromComponentId, wireDef.fromPinId);
        const SubcircuitExposedPin to = resolveEndpoint(wireDef.toComponentId, wireDef.toPinId);
        try {
            connectWireUnlocked(from.instanceId, from.pinId, to.instanceId, to.pinId);
        } catch (const std::exception& err) {
            throw std::runtime_error(
                "subcircuito '" + typeId + "': fio interno inválido " + wireDef.fromComponentId + "." +
                wireDef.fromPinId + " -> " + wireDef.toComponentId + "." + wireDef.toPinId + ": " + err.what());
        }
    }

    std::unordered_map<std::string, SubcircuitExposedPin> exposedPins;
    std::unordered_map<std::string, SubcircuitExposedPin> exposedSignalPins;
    for (const registry::SubcircuitInterfaceDef& ifaceDef : def->interfaceDefs) {
        if (exposedPins.count(ifaceDef.pinId) != 0 || exposedSignalPins.count(ifaceDef.pinId) != 0) {
            throw std::runtime_error("subcircuito '" + typeId + "': pinId de interface duplicado: " + ifaceDef.pinId);
        }
        if (ifaceDef.domain == "signal") {
            // Fronteira Signal Graph: resolve direto pro `components::SignalTunnel` interno que
            // carrega este nome -- NUNCA um `connectors.tunnel` elétrico, e sem nenhum "rename pra
            // nome globalmente único" (ao contrário do elétrico logo abaixo): a identidade de um
            // `SignalTunnel` já é o seu `componentIndex` (globalmente único por instância viva),
            // não um nome comparado contra um registro global como o `Netlist` faz pra túnel
            // elétrico -- ver `SignalTunnel.hpp`.
            const auto signalTunnelIt = std::find_if(
                def->components.begin(), def->components.end(), [&](const registry::SubcircuitComponentDef& c) {
                    return c.typeId == "connectors.signal_tunnel" &&
                           tunnelNameFromPropertiesJson(c.propertiesJson) == ifaceDef.internalTunnel;
                });
            if (signalTunnelIt == def->components.end()) {
                throw std::runtime_error("subcircuito '" + typeId + "': interface de sinal '" + ifaceDef.pinId +
                                          "' referencia signal tunnel interno inexistente: " + ifaceDef.internalTunnel);
            }
            const uint32_t signalTunnelIndex = componentIndexByLocalId.at(signalTunnelIt->id);
            const std::string signalPortId(components::SignalTunnel::kPortId);
            // `ifaceDef.direction` é só metadado de CATÁLOGO (permite a Extension desenhar a seta do
            // pino de fronteira sem instanciar nada) -- a fonte real de verdade é sempre a própria
            // instância `SignalTunnel` (ver doc de `exposedSignalPins`). Uma declaração "in"/"out"
            // que diverge da instância real é rejeitada aqui, na hora da expansão -- nunca
            // silenciosamente ignorada, o que deixaria o catálogo mentindo pro usuário sobre o
            // sentido do fio.
            if (ifaceDef.direction == "in" || ifaceDef.direction == "out") {
                const std::optional<SignalPortDescriptor> resolvedPort =
                    findSignalPortUnlocked(signalTunnelIndex, signalPortId);
                // Convenção deliberada: `direction:"in"` (de fora pra dentro do subcircuito) exige
                // que o `SignalTunnel` interno seja ele próprio um Input (é ele quem tem uma entrada
                // a preencher, dirigida por quem estiver do lado de fora). `direction:"out"` é o
                // espelho: o `SignalTunnel` PUBLICA um valor pra fora, então é Output por dentro.
                const SignalPortDirection requiredInternalDirection =
                    ifaceDef.direction == "in" ? SignalPortDirection::Input : SignalPortDirection::Output;
                if (!resolvedPort || resolvedPort->direction != requiredInternalDirection) {
                    throw std::runtime_error(
                        "subcircuito '" + typeId + "': interface de sinal '" + ifaceDef.pinId +
                        "' declara direction='" + ifaceDef.direction +
                        "' incompatível com a direção real do SignalTunnel interno '" + ifaceDef.internalTunnel + "'");
                }
            }
            exposedSignalPins[ifaceDef.pinId] =
                SubcircuitExposedPin{signalTunnelIndex, signalPortId};
            continue;
        }
        const auto tunnelCompIt = std::find_if(
            def->components.begin(), def->components.end(), [&](const registry::SubcircuitComponentDef& c) {
                return c.typeId == "connectors.tunnel" &&
                       tunnelNameFromPropertiesJson(c.propertiesJson) == ifaceDef.internalTunnel;
            });
        if (tunnelCompIt == def->components.end()) {
            throw std::runtime_error("subcircuito '" + typeId + "': interface '" + ifaceDef.pinId +
                                      "' referencia tunnel interno inexistente: " + ifaceDef.internalTunnel);
        }
        const uint32_t tunnelIndex = componentIndexByLocalId.at(tunnelCompIt->id);
        const std::string externalName = std::to_string(subcircuitInstanceId) + "::" + ifaceDef.internalTunnel;
        setTunnelNameUnlocked(tunnelIndex, "pin", ifaceDef.internalTunnel, externalName);
        exposedPins[ifaceDef.pinId] = SubcircuitExposedPin{tunnelIndex, "pin"};
    }

    std::vector<uint32_t>& children = m_subcircuitChildren[rawId];
    children = std::move(childComponentIndices);
    children.insert(children.end(), childSubcircuitIds.begin(), childSubcircuitIds.end());
    m_subcircuitChildIndexByLocalId[rawId] = std::move(componentIndexByLocalId);

    expansionStack.pop_back();
    return SubcircuitExpansionResult{subcircuitInstanceId, std::move(exposedPins), std::move(exposedSignalPins),
                                      primaryMcuInstanceId};
    } catch (...) {
        // Expansão é uma publicação atômica: nenhum filho criado no staging pode sobreviver a um
        // endpoint inválido, factory ausente, ciclo ou erro de propriedade.
        for (auto it = childSubcircuitIds.rbegin(); it != childSubcircuitIds.rend(); ++it) {
            removeSubcircuitInstanceUnlocked(*it);
        }
        for (auto it = childComponentIndices.rbegin(); it != childComponentIndices.rend(); ++it) {
            removeComponentUnlocked(*it);
        }
        m_subcircuitChildren.erase(rawId);
        m_subcircuitChildIndexByLocalId.erase(rawId);
        if (!expansionStack.empty() && expansionStack.back() == typeId) expansionStack.pop_back();
        throw;
    }
}

void SimulationSession::removeSubcircuitInstance(uint32_t subcircuitInstanceId) {
    runViaCommandQueue([subcircuitInstanceId](SimulationSession& self) {
        self.removeSubcircuitInstanceUnlocked(subcircuitInstanceId);
    });
}

void SimulationSession::removeSubcircuitInstanceUnlocked(uint32_t subcircuitInstanceId) {
    const uint32_t rawId = subcircuitInstanceId & ~kSubcircuitInstanceFlag;
    const auto it = m_subcircuitChildren.find(rawId);
    if (it == m_subcircuitChildren.end()) return; // já removido, idempotente

    for (uint32_t childId : it->second) {
        if ((childId & kSubcircuitInstanceFlag) != 0) {
            removeSubcircuitInstanceUnlocked(childId); // aninhado -- recursivo
        } else {
            removeComponentUnlocked(childId);
        }
    }
    m_subcircuitChildren.erase(it);
    m_subcircuitChildIndexByLocalId.erase(rawId);
}

std::optional<uint32_t> SimulationSession::findSubcircuitChildByLocalId(uint32_t subcircuitInstanceId, const std::string& localId) const {
    // Bug real de concorrência corrigido 2026-07-19 (fase 1, ver
    // .claude/plans/idempotent-floating-cat.md): lia `m_subcircuitChildIndexByLocalId` sem
    // sincronização nenhuma. Ao contrário de `propertySchemaOf` acima, aqui `nullopt` JÁ significa
    // algo visível pro usuário ("componente interno não encontrado", ver
    // CoreApplication.cpp/"setSubcircuitChildProperty"/"getSubcircuitChildInstanceId") -- por isso
    // "ocupado agora" tem que LANÇAR (distinguível), nunca virar silenciosamente o mesmo nullopt de
    // "não existe", senão um usuário editando uma propriedade de Modo Placa bem na hora errada veria
    // "componente interno não encontrado" pra um componente que existe perfeitamente.
    auto result = m_scheduler.trySynchronized([&] { return findSubcircuitChildByLocalIdUnlocked(subcircuitInstanceId, localId); });
    if (!result) throw std::runtime_error("simulacao ocupada; tente novamente");
    return *result;
}

std::optional<uint32_t> SimulationSession::findSubcircuitChildByLocalIdUnlocked(uint32_t subcircuitInstanceId,
                                                                                const std::string& localId) const {
    const uint32_t rawId = subcircuitInstanceId & ~kSubcircuitInstanceFlag;
    const auto it = m_subcircuitChildIndexByLocalId.find(rawId);
    if (it == m_subcircuitChildIndexByLocalId.end()) return std::nullopt;
    const auto childIt = it->second.find(localId);
    if (childIt == it->second.end()) return std::nullopt;
    return childIt->second;
}

std::optional<std::string> SimulationSession::setSubcircuitChildProperty(uint32_t subcircuitInstanceId, const std::string& localId,
                                                                         const std::string& propertyName, const PropertyValue& value,
                                                                         uint64_t* appliedAtNs) {
    return runViaCommandQueue([subcircuitInstanceId, localId, propertyName, value, appliedAtNs](SimulationSession& self) -> std::optional<std::string> {
        std::optional<uint32_t> child = self.findSubcircuitChildByLocalIdUnlocked(subcircuitInstanceId, localId);
        if (!child) return "child_not_found|" + localId;
        // `@neto.prop` sobre um filho que é subsistema aninhado desce um nível por prefixo (mesmo
        // contrato das propriedades por instância de `expandSubcircuit`).
        std::string name = propertyName;
        while ((*child & kSubcircuitInstanceFlag) != 0 && name.size() > 1 && name[0] == '@') {
            const size_t dot = name.find('.', 1);
            if (dot == std::string::npos || dot == 1 || dot + 1 == name.size()) break;
            const std::string innerId = name.substr(1, dot - 1);
            child = self.findSubcircuitChildByLocalIdUnlocked(*child, innerId);
            if (!child) return "child_not_found|" + localId + "/" + innerId;
            name = name.substr(dot + 1);
        }
        if(self.m_runtimeState.executionActive)
            self.m_signalRecorder.requireParameterCapacity(self.m_runtimeState.virtualTimeNs);
        std::optional<std::string> error = self.setPropertyUnlocked(*child, name, value);
        if (!error) self.notePropertyAppliedUnlocked(*child, name, value, appliedAtNs);
        return error;
    });
}

std::vector<uint8_t> SimulationSession::getComponentState(uint32_t componentIndex) const {
    auto result = m_scheduler.trySynchronized([&] {
    IComponentModel* instance = m_componentInstances.at(componentIndex).get();
    if (!instance) throw std::runtime_error("getComponentState: componente removido");
    // Mesma regra da telemetria (`captureComponentTelemetryStatesUnlocked`): a saída de um bloco de
    // controle vive no SignalRuntime e só é copiada para o bloco quando alguém a lê -- sem isto a
    // leitura direta devolvia 0 para nível/vazão/pressão de um modelo de processo.
    const_cast<SimulationSession*>(this)->sampleSignalMathOutputsUnlocked({componentIndex});

    // Oscope's full 4-channel ring fits in this bounded buffer; components
    // with smaller state still return only their bytes actually written.
    // Oscope's ring buffer is intentionally larger than the compact telemetry
    // ABI. The full state stays under the component state safety limit.
    return readComponentStateWithGrowth(*instance, 2 * 1024 * 1024, false);
    });
    if (!result) throw std::runtime_error("simulacao ocupada; telemetria adiada");
    return std::move(*result);
}

std::vector<uint8_t> SimulationSession::getComponentTelemetryState(uint32_t componentIndex) {
    auto states = getComponentTelemetryStates({componentIndex});
    return states.empty() ? std::vector<uint8_t>{} : std::move(states.front());
}

void SimulationSession::requestTelemetrySnapshotRefresh() {
    {
        std::lock_guard<std::mutex> lock(m_telemetrySnapshotMutex);
        if (m_telemetryRefreshQueued) return;
        m_telemetryRefreshQueued = true;
    }
    try {
        enqueueCommand([](SimulationSession& self) {
            {
                std::lock_guard<std::mutex> lock(self.m_telemetrySnapshotMutex);
                self.m_telemetryRefreshQueued = false;
            }
            // Capture on the owning worker, even when a quiet/capped circuit
            // has no new electrical step. Never expose an unsettled state.
            if (self.m_scheduler.dirtySet().empty() && self.m_scheduler.lastSettleConvergedUnlocked()) {
                self.publishTelemetrySnapshotIfRequested(self.m_scheduler.nowNsUnlocked());
            }
        });
    } catch (...) {
        std::lock_guard<std::mutex> lock(m_telemetrySnapshotMutex);
        m_telemetryRefreshQueued = false;
        throw;
    }
}

std::vector<std::vector<uint8_t>> SimulationSession::getComponentTelemetryStates(
    const std::vector<uint32_t>& componentIndices,
    const std::vector<uint32_t>& historyChannels,
    std::vector<std::optional<ComponentTelemetryHistoryStats>>* historyStats) {
    if (!historyChannels.empty() && historyChannels.size() != componentIndices.size())
        throw std::invalid_argument("getComponentTelemetryStates: historyChannels size mismatch");
    if (historyStats) historyStats->assign(componentIndices.size(), std::nullopt);
    std::unordered_map<uint32_t, uint32_t> requestedHistory;
    for (size_t index = 0; index < historyChannels.size(); ++index) {
        if (historyChannels[index] > 0) requestedHistory[componentIndices[index]] = historyChannels[index];
    }
    if (!m_scheduler.isRunning()) {
        std::vector<std::vector<uint8_t>> states =
            captureComponentTelemetryStatesUnlocked(componentIndices, requestedHistory);
        if (historyStats) {
            for (size_t index = 0; index < componentIndices.size(); ++index) {
                if (!requestedHistory.contains(componentIndices[index]) ||
                    componentIndices[index] >= m_componentInstances.size() ||
                    !m_componentInstances[componentIndices[index]]) continue;
                (*historyStats)[index] = instrumentHistoryStats(m_componentInstances[componentIndices[index]].get());
            }
        }
        return states;
    }

    std::shared_ptr<const ComponentTelemetrySnapshot> snapshot;
    {
        std::lock_guard<std::mutex> lock(m_telemetrySnapshotMutex);
        for (uint32_t componentIndex : componentIndices) m_telemetrySubscriptions.insert(componentIndex);
        for (const auto& [componentIndex, channels] : requestedHistory)
            m_telemetryHistorySubscriptions[componentIndex] = channels;
        ++m_telemetryRequestedGeneration;
        m_telemetryRequestPending.store(true, std::memory_order_release);
        snapshot = m_publishedTelemetrySnapshot;
    }

    requestTelemetrySnapshotRefresh();
    std::vector<std::vector<uint8_t>> states;
    states.reserve(componentIndices.size());
    for (uint32_t componentIndex : componentIndices) {
        if (!snapshot || componentIndex >= snapshot->states.size() || !snapshot->states[componentIndex])
            throw std::runtime_error("telemetria ainda nao publicada; tente novamente");
        const auto history = requestedHistory.find(componentIndex);
        if (history != requestedHistory.end() &&
            snapshot->states[componentIndex]->size() < static_cast<size_t>(history->second) * 8 + 4)
            throw std::runtime_error("historico de telemetria ainda nao publicado; tente novamente");
        states.push_back(*snapshot->states[componentIndex]);
        if (historyStats && componentIndex < snapshot->historyStats.size())
            (*historyStats)[states.size() - 1] = snapshot->historyStats[componentIndex];
    }
    return states;
}

InstrumentHistorySnapshot SimulationSession::instrumentHistorySnapshotUnlocked(uint32_t componentIndex) {
    if(componentIndex>=m_componentInstances.size() || !m_componentInstances[componentIndex])
        throw std::invalid_argument("instrumento removido ou inexistente");
    auto& instance=*m_componentInstances[componentIndex];
    const auto stats=instrumentHistoryStats(&instance);
    if(!stats) throw std::invalid_argument("historico por sequencia requer instrumento nativo");
    // Native instruments return zero for an undersized buffer. Their exact size
    // avoids treating a full ring as empty; no persistent telemetry subscription.
    const auto* audio=dynamic_cast<const components::AudioOut*>(&instance);
    const size_t capacity=audio?audio->historyStateSize():stats->vectorHistory
        ? static_cast<components::LogicAnalyzer&>(instance).historyStateSize()
        : static_cast<components::Oscope&>(instance).historyStateSize();
    if(capacity>kMaxComponentStateBytes) throw std::runtime_error("historico nativo excede limite de estado");
    std::vector<uint8_t> state(capacity);
    if(instance.getState(state.data(),state.size())!=capacity)
        throw std::runtime_error("tamanho de historico mudou durante captura nativa");
    return InstrumentHistorySnapshot{std::move(state),*stats};
}

InstrumentHistorySnapshot SimulationSession::getInstrumentHistorySnapshot(uint32_t componentIndex) {
    return runViaCommandQueue([componentIndex](SimulationSession& self) {
        return self.instrumentHistorySnapshotUnlocked(componentIndex);
    });
}

uint64_t SimulationSession::instrumentIssuedUntilNs() const {
    uint64_t issued=0;
    for(uint32_t index:m_mcuComponentIndices) {
        const auto* component=static_cast<const mcu::McuComponent*>(m_componentInstances[index].get());
        if(const auto frontier=component->lockstepIssuedUntilNs())issued=std::max(issued,*frontier);
    }
    return issued;
}

uint32_t SimulationSession::subscribeInstrumentHistory(uint32_t componentIndex, const std::string& captureKey) {
    return runViaCommandQueue([componentIndex, captureKey](SimulationSession& self) {
        const auto initial = self.instrumentHistorySnapshotUnlocked(componentIndex);
        auto* analog = dynamic_cast<components::Oscope*>(self.m_componentInstances[componentIndex].get());
        auto* digital = dynamic_cast<components::LogicAnalyzer*>(self.m_componentInstances[componentIndex].get());
        auto* audio = dynamic_cast<components::AudioOut*>(self.m_componentInstances[componentIndex].get());
        const uint64_t capacity = audio?components::AudioOut::kHistoryCapacity:analog ? components::Oscope::kHistoryCapacity : components::LogicAnalyzer::kHistoryCapacity;
        const uint64_t maximum = audio?audio->maximumHistoryStateSize():analog ? analog->maximumHistoryStateSize() : digital->maximumHistoryStateSize();
        if (maximum > kMaxComponentStateBytes) throw std::runtime_error("captura nativa excede limite de estado");
        auto registration = self.m_instrumentCaptures.subscribe(componentIndex, capacity, maximum,
            [&self, componentIndex] { return *instrumentHistoryStats(self.m_componentInstances[componentIndex].get()); },
            [&self, componentIndex] { return self.instrumentHistorySnapshotUnlocked(componentIndex); },
            [&self] { return self.m_scheduler.nowNsUnlocked(); },
            !self.m_runtimeState.executionActive && initial.stats.bufferedSamples > 0, captureKey, self.instrumentIssuedUntilNs());
        if (registration.created) {
            if (analog) analog->setHistoryRetentionGuard(registration.guard);
            else if(digital) digital->setHistoryRetentionGuard(registration.guard);
            else audio->setHistoryRetentionGuard(registration.guard);
        }
        self.m_instrumentCaptures.advanceLimit(self.m_scheduler.nowNsUnlocked(), self.m_runtimeState.virtualTimeNs,
            self.m_instrumentCaptures.hasActive()?self.instrumentIssuedUntilNs():0);
        self.m_scheduler.notifyAdvanceLimitChanged();
        return registration.id;
    });
}

InstrumentCaptureView SimulationSession::getInstrumentCapture(uint32_t subscriptionId) {
    return runViaCommandQueue([subscriptionId](SimulationSession& self) {
        self.m_instrumentCaptures.advanceLimit(self.m_scheduler.nowNsUnlocked(), self.m_runtimeState.virtualTimeNs,
            self.m_instrumentCaptures.hasActive()?self.instrumentIssuedUntilNs():0);
        return self.m_instrumentCaptures.view(subscriptionId);
    });
}

void SimulationSession::noteInstrumentHistoryDelivered(uint32_t subscriptionId, uint64_t generation, uint64_t from, uint64_t to) {
    runViaCommandQueue([=](SimulationSession& self) {
        self.m_instrumentCaptures.delivered(subscriptionId, generation, from, to);
    });
}

bool SimulationSession::acknowledgeInstrumentHistory(uint32_t subscriptionId, uint64_t generation, uint64_t to) {
    return runViaCommandQueue([=](SimulationSession& self) {
        const bool accepted = self.m_instrumentCaptures.acknowledge(subscriptionId, generation, to);
        if (accepted) self.m_scheduler.notifyAdvanceLimitChanged();
        return accepted;
    });
}

bool SimulationSession::unsubscribeInstrumentHistory(uint32_t subscriptionId) {
    return runViaCommandQueue([subscriptionId](SimulationSession& self) {
        const bool removed = self.m_instrumentCaptures.unsubscribe(subscriptionId);
        if (removed) self.m_scheduler.notifyAdvanceLimitChanged();
        return removed;
    });
}

bool SimulationSession::unsubscribeInstrumentHistory(const std::string& captureKey) {
    return runViaCommandQueue([captureKey](SimulationSession& self) {
        const bool removed = self.m_instrumentCaptures.unsubscribe(captureKey);
        if (removed) self.m_scheduler.notifyAdvanceLimitChanged();
        return removed;
    });
}

TelemetryFrameSnapshot SimulationSession::getTelemetryFrameSnapshot(
    const std::vector<uint32_t>& componentIndices) {
    if (!m_scheduler.isRunning()) {
        TelemetryFrameSnapshot frame;
        frame.planGeneration = m_runtimeState.planGeneration;
        frame.telemetryGeneration = m_telemetryFrameGeneration.fetch_add(1, std::memory_order_relaxed) + 1;
        frame.timestampNs = m_scheduler.nowNs();
        frame.nodeVoltages = currentSnapshot();
        const uint64_t rawFrameLimit = m_resourceGovernor.budget().telemetryQueueBytes / 2;
        uint64_t capturedBytes = 0;
        frame.componentStates.reserve(componentIndices.size());
        for (uint32_t componentIndex : componentIndices) {
            std::vector<std::vector<uint8_t>> captured =
                captureComponentTelemetryStatesUnlocked({componentIndex});
            if (captured.front().size() > rawFrameLimit - std::min(rawFrameLimit, capturedBytes))
                throw std::runtime_error("frame de telemetria excede ResourceBudget");
            capturedBytes += captured.front().size();
            frame.componentStates.push_back(std::move(captured.front()));
        }
        return frame;
    }

    std::shared_ptr<const ComponentTelemetrySnapshot> snapshot;
    uint64_t requested = 0;
    {
        std::lock_guard<std::mutex> lock(m_telemetrySnapshotMutex);
        m_telemetrySubscriptions.clear();
        for (uint32_t componentIndex : componentIndices) m_telemetrySubscriptions.insert(componentIndex);
        ++m_telemetryRequestedGeneration;
        m_telemetryRequestPending.store(true, std::memory_order_release);
        requested = m_telemetryRequestedGeneration;
        snapshot = m_publishedTelemetrySnapshot;
    }
    requestTelemetrySnapshotRefresh();
    // Andando, cada pedido leva o quadro que o pedido anterior mandou tirar, e o próximo vem logo. Pausada, este pode ser o
    // último (o depurador parou numa linha, o botão Pausar): o dele mesmo, que a worker tira assim que vê o pedido.
    for (int attempt = 0; attempt < 100 && m_scheduler.isPaused(); ++attempt) {
        {
            std::lock_guard<std::mutex> lock(m_telemetrySnapshotMutex);
            snapshot = m_publishedTelemetrySnapshot;
            if (m_telemetryPublishedGeneration == requested) break;
        }
        std::this_thread::sleep_for(std::chrono::microseconds(500));
    }
    if (!snapshot) throw std::runtime_error("telemetria ainda nao publicada; tente novamente");

    TelemetryFrameSnapshot frame;
    frame.planGeneration = snapshot->planGeneration;
    frame.telemetryGeneration = snapshot->telemetryGeneration;
    frame.timestampNs = snapshot->timestampNs;
    frame.nodeVoltages = snapshot->nodeVoltages;
    frame.componentStates.reserve(componentIndices.size());
    for (uint32_t componentIndex : componentIndices) {
        if (componentIndex >= snapshot->states.size() || !snapshot->states[componentIndex])
            throw std::runtime_error("telemetria ainda nao publicada; tente novamente");
        frame.componentStates.push_back(*snapshot->states[componentIndex]);
    }
    return frame;
}

std::vector<double> SimulationSession::nodeVoltagesOfPins(
    const std::vector<std::pair<uint32_t, std::string>>& probes) const {
    auto result = m_scheduler.trySynchronized([&] {
        std::vector<double> values;
        values.reserve(probes.size());
        for (const auto& [component, pinId] : probes) {
            const uint32_t slot = m_netlist.pinSlotsOf(component).at(pinId);
            const uint32_t node = m_topology.slotToNode.at(slot);
            values.push_back(m_nodeVoltages.at(node));
        }
        return values;
    });
    if (!result) throw std::runtime_error("simulacao ocupada; telemetria adiada");
    return std::move(*result);
}

PluginHealthStatus SimulationSession::componentHealth(uint32_t componentIndex) const {
    // Bug real de concorrência corrigido 2026-07-19 (fase 1, ver
    // .claude/plans/idempotent-floating-cat.md): lia/chamava `m_componentInstances`/`health()` sem
    // sincronização nenhuma, concorrente com stamp()/onEvent() da thread do Scheduler no mesmo
    // objeto. Mesmo padrão de `getComponentState`/`nodeVoltageOfPin` (lança em vez de devolver um
    // valor parcial/inventado quando ocupado -- não existe "PluginHealthStatus vazio" seguro aqui).
    auto result = m_scheduler.trySynchronized([&]() -> PluginHealthStatus {
        IComponentModel* instance = m_componentInstances.at(componentIndex).get();
        if (!instance) throw std::runtime_error("componentHealth: componente removido");
        return instance->health();
    });
    if (!result) throw std::runtime_error("simulacao ocupada; telemetria adiada");
    return *result;
}

std::optional<double> SimulationSession::componentCurrent(uint32_t componentIndex) const {
    // Achado 2026-09-29 (core_bootstrap T4b3 intermitente): esta leitura usava trySynchronized() e
    // devolvia "sem corrente" sempre que a worker segurava o mutex do Scheduler. Com a simulação
    // livre, a worker só o solta por instantes entre ciclos: numa falha medida, 100 leituras em 2 s
    // encontraram o mutex ocupado. Com a worker rodando, lê o snapshot publicado a cada passo
    // estável, como as tensões de nó: nunca espera atrás dela e nunca confunde "ocupado" com "sem
    // corrente".
    if (m_scheduler.isRunning()) {
        const std::shared_ptr<const NodeVoltageSnapshot> snapshot = currentSnapshot();
        if (snapshot && componentIndex < snapshot->componentCurrents.size()) {
            return snapshot->componentCurrents[componentIndex];
        }
    }
    // Sem worker (sessão síncrona, testes que chamam settleStep() direto) nenhum passo estável
    // publica snapshot: lê a instância, sem esperar, como nodeVoltageOfPin(). Também cobre um
    // componente adicionado depois do último snapshot.
    auto result = m_scheduler.trySynchronized([&]() -> std::optional<double> {
        if (componentIndex >= m_componentInstances.size()) return std::nullopt;
        IComponentModel* instance = m_componentInstances[componentIndex].get();
        if (!instance) return std::nullopt;
        return instance->current();
    });
    if (!result) return std::nullopt;
    return *result;
}

RuntimeLaunchIdentity SimulationSession::loadMcuFirmware(uint32_t componentIndex, const std::filesystem::path& firmwarePath,
                                                          const std::string& arenaName, const std::string& qemuBinaryOverride,
                                                          McuDebugOptions debug) {
    // A running in-process vCPU owns TLS/RCU on the simulation worker. Stop
    // its previous firmware there before rebuilding the attachment from IPC.
    // The existing load path keeps its deferred scheduler calls outside locks.
    if (m_scheduler.isRunning() && !m_scheduler.isCurrentThreadWorker()) {
        runViaCommandQueue([componentIndex](SimulationSession& self) {
            self.stopMcuFirmware(componentIndex);
        });
    }
    IComponentModel* instance = m_componentInstances.at(componentIndex).get();
    if (!instance) throw std::runtime_error("loadMcuFirmware: componente removido");
    auto* mcu = dynamic_cast<mcu::McuComponent*>(instance);
    if (!mcu) throw std::runtime_error("loadMcuFirmware: componente nao e MCU/QEMU");
    if (!m_runtimeState.executionActive || m_runtimeState.sessionExecutionId == 0)
        throw std::runtime_error("loadMcuFirmware requer execucao ativa");
    const RuntimeLaunchIdentity identity{
        m_runtimeState.sessionExecutionId,
        mcu->runtimeInstanceId(),
        mcu->reserveLaunchGeneration()};
    mcu->loadFirmware(firmwarePath, arenaName, qemuBinaryOverride, debug, identity);
    return identity;
}

void SimulationSession::stopMcuFirmware(uint32_t componentIndex) {
    if (m_scheduler.hasOwnerWorker() && !m_scheduler.isCurrentThreadWorker()) {
        runViaCommandQueue([componentIndex](SimulationSession& self) { self.stopMcuFirmware(componentIndex); });
        return;
    }
    IComponentModel* instance = m_componentInstances.at(componentIndex).get();
    auto* mcu = dynamic_cast<mcu::McuComponent*>(instance);
    if (!mcu) throw std::runtime_error("stopMcuFirmware: componente nao e MCU/QEMU");
    mcu->stopFirmware();
}

void SimulationSession::settleMcuDebug(uint32_t componentIndex) {
    const auto mcuAt = [this, componentIndex] {
        auto* mcu = componentIndex < m_componentInstances.size()
                        ? dynamic_cast<mcu::McuComponent*>(m_componentInstances[componentIndex].get()) : nullptr;
        if (!mcu) throw std::runtime_error("settleMcuDebug: componente nao e MCU/QEMU");
        return mcu;
    };
    if (!m_scheduler.isRunning() || m_scheduler.isPaused()) {
        mcuAt();
        m_scheduler.markDirty(componentIndex);
        m_scheduler.step(0);
        return;
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (std::chrono::steady_clock::now() < deadline && m_scheduler.isRunning() && !m_scheduler.isPaused()) {
        bool stalePins = false;
        if (m_scheduler.synchronized([&] {
                mcu::McuComponent* mcu = mcuAt();
                if (!mcu->caughtUpWithArtifact() || !m_scheduler.dirtySet().empty()) return false;
                stalePins = mcu->isolatedVoltagesStale();
                if (stalePins) return false;
                // Quem pediu pausa e lê as tensões em seguida. Andando, a foto sai no máximo a cada milissegundo: a do
                // último passo ainda não saiu, e a tela mostrava o pino como antes da linha executada.
                publishSnapshot();
                return true;
            })) return;
        if (stalePins) m_scheduler.markDirty(componentIndex); // os pinos sem fio, que a tela também mostra
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void SimulationSession::stopSimulation() {
    if(m_shutdownComplete)return;
    if(m_scheduler.hasOwnerWorker() && hasLiveCheckedMcuService()){
        // Pause also breaks a non-convergent settle, allowing an owner task
        // outside the Scheduler lock to retire all borrowed CPU bindings.
        m_scheduler.pause();
        auto stop=[this]{
            for(uint32_t index:m_mcuComponentIndices)
                static_cast<mcu::McuComponent*>(m_componentInstances[index].get())->stopFirmware();
            finishStopSimulation(true);
        };
        if(m_scheduler.isCurrentThreadWorker())stop();else m_scheduler.submitOwnerTask(std::move(stop)).get();
        return;
    }
    // Unwind library fibers while their owning worker still exists. The
    // remaining component/session teardown stays after Scheduler::stop().
    if (m_scheduler.isRunning() && !m_scheduler.isCurrentThreadWorker()) {
        runViaCommandQueue([](SimulationSession& self) {
            for (uint32_t index : self.m_mcuComponentIndices)
                static_cast<mcu::McuComponent*>(self.m_componentInstances[index].get())->stopFirmware();
            self.closeCheckedMcuService();
        });
    }
    // Primeiro interrompe a worker: nenhum componente pode voltar a agendar trabalho enquanto as
    // MCUs são encerradas. reset() também limpa dirty/events, volta o relógio a zero e despausa.
    m_scheduler.stop();
    finishStopSimulation(false);
}
void SimulationSession::finishStopSimulation(bool retainOwner) {
    // Producers can no longer acquire samples. Seal the digital tail before
    // device teardown/reset can report pin cleanup as if it were guest work.
    for (uint32_t index : m_activeComponentIndices) {
        if (auto* analyzer = dynamic_cast<components::LogicAnalyzer*>(m_componentInstances[index].get()))
            analyzer->closeHistory();
        if (auto* scope = dynamic_cast<components::Oscope*>(m_componentInstances[index].get()))
            scope->closeHistory();
        if (auto* audio = dynamic_cast<components::AudioOut*>(m_componentInstances[index].get()))
            audio->closeHistory();
    }
    m_instrumentCaptures.closeAll();
    // No owner join while holding the identity lock. The ordinary worker has
    // joined; retained execution teardown is serialized on that same owner.
    std::lock_guard<std::mutex> identityLock(m_executionIdentityMutex);
    for (uint32_t index : m_mcuComponentIndices) {
        static_cast<mcu::McuComponent*>(m_componentInstances[index].get())->stopFirmware();
    }
    for (const uint32_t index : m_fpgaComponentIndices) {
        static_cast<fpga::FpgaComponent*>(m_componentInstances[index].get())->stop();
    }
    for (uint32_t index : m_plcComponentIndices) {
        auto* plcComponent = static_cast<plc::PlcComponent*>(m_componentInstances[index].get());
        if (plc::PlcRuntime* runtime = plcComponent->runtime()) runtime->shutdown();
    }
    m_pythonRuntime.shutdown();
    if(retainOwner)m_scheduler.parkOwnerAndReset();else m_scheduler.reset();
    m_nativeSamplingScheduledNs.reset();
    m_runtimeState.executionActive = false;
    m_runtimeState.virtualTimeNs = 0;
    m_runtimeState.signals.reset();
    m_signalBoundaryScheduledNs.reset();
    ++m_signalScheduleGeneration;
    m_plcScanScheduledNs.clear();
    m_plcEventPrevious.clear();
    m_pythonScanScheduledNs.clear();
    m_pythonDuePeriods.clear();
    m_pythonBlockFaultReported.clear();
    for (auto& [componentIndex, generation] : m_plcScanGeneration) ++generation;
}

std::string SimulationSession::mcuLogs(uint32_t componentIndex) const {
    IComponentModel* instance = m_componentInstances.at(componentIndex).get();
    if (!instance) throw std::runtime_error("getMcuLogs: componente removido");
    const auto* mcu = dynamic_cast<const mcu::McuComponent*>(instance);
    if (!mcu) throw std::runtime_error("getMcuLogs: componente nao e MCU/QEMU");
    return mcu->qemuLogs();
}

void SimulationSession::setFpgaConfig(uint32_t componentIndex, std::vector<std::string> sources,
                                      std::string topEntity, std::string standard) {
    runViaCommandQueue([componentIndex, sources = std::move(sources), topEntity = std::move(topEntity),
                        standard = std::move(standard)](SimulationSession& self) mutable {
        if (self.m_scheduler.isRunning()) {
            throw std::runtime_error("setFpgaConfig requer simulacao parada para publicar ExternalBindingPlan");
        }
        IComponentModel* instance = self.m_componentInstances.at(componentIndex).get();
        if (!instance) throw std::runtime_error("setFpgaConfig: componente removido");
        auto* fpgaComponent = dynamic_cast<fpga::FpgaComponent*>(instance);
        if (!fpgaComponent) throw std::runtime_error("setFpgaConfig: componente nao e FPGA");
        fpgaComponent->setSources(std::move(sources), std::move(topEntity), std::move(standard));
        self.invalidatePlan(simulation::PlanDomain::External);
    });
}

void SimulationSession::runFpga(uint32_t componentIndex) {
    runViaCommandQueue([componentIndex](SimulationSession& self) {
        IComponentModel* instance = self.m_componentInstances.at(componentIndex).get();
        if (!instance) throw std::runtime_error("runFpga: componente removido");
        auto* fpgaComponent = dynamic_cast<fpga::FpgaComponent*>(instance);
        if (!fpgaComponent) throw std::runtime_error("runFpga: componente nao e FPGA");
        if (!fpgaComponent->controller().isRunning()) fpgaComponent->start();
    });
}

void SimulationSession::stopFpga(uint32_t componentIndex) {
    runViaCommandQueue([componentIndex](SimulationSession& self) {
        IComponentModel* instance = self.m_componentInstances.at(componentIndex).get();
        if (!instance) throw std::runtime_error("stopFpga: componente removido");
        auto* fpgaComponent = dynamic_cast<fpga::FpgaComponent*>(instance);
        if (!fpgaComponent) throw std::runtime_error("stopFpga: componente nao e FPGA");
        fpgaComponent->stop();
    });
}

void SimulationSession::restartFpga(uint32_t componentIndex) {
    runViaCommandQueue([componentIndex](SimulationSession& self) {
        IComponentModel* instance = self.m_componentInstances.at(componentIndex).get();
        if (!instance) throw std::runtime_error("restartFpga: componente removido");
        auto* fpgaComponent = dynamic_cast<fpga::FpgaComponent*>(instance);
        if (!fpgaComponent) throw std::runtime_error("restartFpga: componente nao e FPGA");
        fpgaComponent->restart();
    });
}

std::string SimulationSession::fpgaLogs(uint32_t componentIndex) const {
    auto result = m_scheduler.trySynchronized([&] {
        IComponentModel* instance = m_componentInstances.at(componentIndex).get();
        if (!instance) throw std::runtime_error("getFpgaLogs: componente removido");
        const auto* fpgaComponent = dynamic_cast<const fpga::FpgaComponent*>(instance);
        if (!fpgaComponent) throw std::runtime_error("getFpgaLogs: componente nao e FPGA");
        return fpgaComponent->logs();
    });
    if (!result) throw std::runtime_error("simulacao ocupada; logs FPGA adiados");
    return *result;
}

mcu::McuComponent* SimulationSession::mcuComponentForTesting(uint32_t componentIndex) const {
    if (componentIndex >= m_componentInstances.size()) return nullptr;
    IComponentModel* instance = m_componentInstances[componentIndex].get();
    return instance ? dynamic_cast<mcu::McuComponent*>(instance) : nullptr;
}

std::optional<uint64_t> SimulationSession::firstMcuVirtualTimeNs() const {
    for (uint32_t index : m_mcuComponentIndices) {
        auto* mcu = static_cast<mcu::McuComponent*>(m_componentInstances[index].get());
        if (!mcu->vnextBActive() && !mcu->arenaBridge().arena()) continue;
        // Achado 2026-07-22: `arena->qemuTime` nunca é escrito pelo QEMU real (campo morto, ver
        // comentário de `McuComponent::latestVirtualTimeNs()`) -- lê-lo direto sempre dava 0,
        // fazendo o indicador "MCU real-time ratio" ficar preso em 0% pra sempre, mesmo com o MCU
        // rodando normalmente.
        return mcu->clockNs();
    }
    return std::nullopt;
}

std::optional<uint64_t> SimulationSession::computeSlowestMcuPositionNs() {
    const auto now = std::chrono::steady_clock::now();
    std::optional<uint64_t> slowest;
    for (uint32_t i : m_mcuComponentIndices) {
        auto* mcu = static_cast<mcu::McuComponent*>(m_componentInstances[i].get());
        // Em lockstep o teto é exato e não passa por aqui (computeLockstepMcuLimitNs()): nem folga,
        // nem exclusão por inatividade -- um guest parado esperando o Core não está "lento".
        if ((!mcu->vnextBActive() && !mcu->arenaBridge().arena()) || mcu->lockstepLimitNs()) {
            m_mcuPositionTracking.erase(i);
            continue;
        }
        // Achado 2026-07-23: cheguei a tratar "arena aberta, zero eventos despachados ainda" como
        // posição 0 (em vez de nullopt) pra prender o teto perto do piso durante o boot -- reduzia
        // um salto real de Scheduler::nowNs() observado em teste sintético (~22s -> ~7s), mas
        // criava uma regressão pior: `session_restart_stress` roda cada ciclo por só 600ms de
        // parede, bem abaixo de `kStaleMcuTimeout` (1s) -- um MCU recém-recarregado que ainda não
        // produziu nenhum evento ficava com o teto travado perto de zero pelo ciclo INTEIRO, sem
        // tempo de a exclusão por staleness entrar em ação. Revertido: um MCU sem posição ainda
        // continua EXCLUÍDO do cálculo (comportamento original), não contribuindo pro teto até
        // processar seu primeiro evento de verdade -- ver .spec, seção 32.3.5, pra o porquê essa
        // troca acabou não sendo necessária (a causa raiz investigada está fora do Core).
        const std::optional<uint64_t> position = mcu->pacingPositionNs();
        if (!position) {
            m_mcuPositionTracking.erase(i); // sem dado ainda -- nao ha o que rastrear.
            continue;
        }

        auto& tracking = m_mcuPositionTracking[i];
        if (*position != tracking.lastPositionNs || tracking.lastChangeWallTime == std::chrono::steady_clock::time_point{}) {
            tracking.lastPositionNs = *position;
            tracking.lastChangeWallTime = now;
        }
        // Achado 2026-07-23 (McuComponentLivePollThreadTest com 2 MCUs): um MCU que parou de
        // produzir eventos novos (ficou ocioso, ou -- em produção -- genuinamente dormindo) fica
        // com a posição CONGELADA -- sem isto, esse valor antigo travaria o teto pra sempre, mesmo
        // esse MCU não estando "lento" de verdade, só quieto. Ver McuPositionTracking no .hpp.
        if (now - tracking.lastChangeWallTime > kStaleMcuTimeout) continue;

        slowest = slowest ? std::min(*slowest, *position) : *position;
    }
    return slowest;
}

/* Achado 2026-09-29 (1000 bytes a 115200 baud levavam ~480-600 ms simulados em vez de 86,8 ms): cada
 * byte de TX custava ~10 bordas no pino da MCU e ~10 timers no decodificador do LasecPlot, cada uma
 * com um settle. A 115200 baud contínuos o Core não acompanhava o tempo real, a fila da arena
 * enchia e o QEMU parava de drenar o FIFO da UART. Um pino só dispensa as bordas quando nada no seu
 * nó depende delas: além do próprio pino, só túneis (continuidade pura) e o RX de um LasecPlot
 * cujo texto já vem do tap byte-exato desse mesmo pino (ver tryDrainUartRx). Qualquer outro
 * componente -- ponta de prova, LED, resistor, outro receptor, outro pino de MCU -- mantém o
 * caminho bit-a-bit. LASECSIMUL_UART_TX_FRAME_MODE=bit força o caminho bit-a-bit em todo pino. */
PinObservation SimulationSession::mcuPinTransitionsObservedUnlocked(uint32_t mcuIndex, size_t localPinIndex) const {
    auto* mcu = static_cast<mcu::McuComponent*>(m_componentInstances[mcuIndex].get());
    const std::optional<uint32_t> node = nodeOfPinUnlocked(mcuIndex, localPinIndex);
    if (!node) return PinObservation::Edges;
    if (nodeInPauseConditionUnlocked(*node)) return PinObservation::Edges;

    // Um instrumento de aquisição não precisa de fio no nó: o canal dele pode citar o pino ou o túnel.
    bool sampled = false;
    for (const simulation::SignalPlan::Subscriber& subscriber : m_runtimeState.resolvedSignalSubscribers) {
        const bool onNode = std::any_of(subscriber.channels.begin(), subscriber.channels.end(), [&](const auto& route) {
            return std::find(route.nodeIndices.begin(), route.nodeIndices.end(), *node) != route.nodeIndices.end();
        });
        if (!onNode) continue;
        if (!m_componentInstances[subscriber.componentIndex]->samplesWires(0)) return PinObservation::Edges;
        sampled = true;
    }

    std::optional<bool> hasTap;
    for (const simulation::NodePinRef& ref : m_topology.pinRefsByNode[*node]) {
        if (ref.componentIndex == mcuIndex && ref.localPinIndex == localPinIndex) continue;
        if (ref.componentIndex >= m_componentInstances.size() || !m_componentInstances[ref.componentIndex])
            return PinObservation::Edges;
        IComponentModel& other = *m_componentInstances[ref.componentIndex];
        const std::string_view typeId = other.typeId();
        if (typeId == "connectors.tunnel") continue;
        // Os dois mostram os bytes do tap da USART (tryDrainUartRx), nunca os bits do fio.
        if (typeId == "peripherals.lasecplot" || typeId == "peripherals.serialterm") {
            const std::span<Pin> otherPins = other.pins();
            const bool rxPin = ref.localPinIndex < otherPins.size() &&
                               (otherPins[ref.localPinIndex].id == "rx" || otherPins[ref.localPinIndex].id == "RX");
            if (!hasTap) hasTap = mcu->pinHasUartTxWireTap(localPinIndex);
            if (rxPin && *hasTap) continue;
        }
        if (!other.samplesWires(ref.localPinIndex)) return PinObservation::Edges;
        sampled = true;
    }
    return sampled ? PinObservation::Sampled : PinObservation::None;
}

/* LQEMU (docs/85), ABI 3.12: o que este pino faz pode chegar a um pino de MCU pelo circuito? Percorre o circuito a partir do nó
 * dele, passando por qualquer componente (um resistor, um LED, um bloco, um dispositivo: na dúvida, ele leva a mudança aos outros
 * pinos dele e, pelos fios de sinal, aos blocos ligados nele), e para no terra, nos trilhos e nos instrumentos que só olham o pino
 * (samplesWires). Nenhum MCU é atravessado: o que passa por um é o firmware dele. `reach`: qualquer MCU; só outro (o caminho é
 * o mesmo nos dois sentidos: é também se um pino de outro MCU pode chegar a este); ou só este. Um túnel de sinal no circuito:
 * chega (sem análise dele). */
bool SimulationSession::mcuPinReachesUnlocked(uint32_t mcuIndex, size_t localPinIndex, McuReach reach) const {
    const std::optional<uint32_t> start = nodeOfPinUnlocked(mcuIndex, localPinIndex);
    if (!start) return false;
    const auto heldByRail = [this](uint32_t node) {
        for (const simulation::NodePinRef& ref : m_topology.pinRefsByNode[node]) {
            const IComponentModel* other = ref.componentIndex < m_componentInstances.size()
                                               ? m_componentInstances[ref.componentIndex].get() : nullptr;
            if (other && (other->isGroundReference() || std::string_view(other->typeId()) == "sources.rail")) return true;
        }
        return false;
    };
    if (heldByRail(*start)) return false;
    const auto isMcu = [this](uint32_t component) {
        return std::find(m_mcuComponentIndices.begin(), m_mcuComponentIndices.end(), component) != m_mcuComponentIndices.end();
    };
    const auto reachesMcu = [&](uint32_t component) {
        return reach == McuReach::Any || (reach == McuReach::Self) == (component == mcuIndex);
    };
    std::vector<bool> seenNode(m_topology.pinRefsByNode.size(), false), seenComponent(m_componentInstances.size(), false);
    std::vector<uint32_t> pendingNodes{*start}, pendingComponents;
    seenNode[*start] = true;
    // Um componente alcançado leva a mudança aos nós dos pinos dele e aos componentes dos fios de sinal dele
    const auto reachComponent = [&](uint32_t component) -> bool {
        if (component >= m_componentInstances.size() || !m_componentInstances[component]) return true;
        if (seenComponent[component]) return false;
        seenComponent[component] = true;
        if (std::string_view(m_componentInstances[component]->typeId()) == "connectors.signal_tunnel") return true;
        pendingComponents.push_back(component);
        return false;
    };
    while (!pendingNodes.empty() || !pendingComponents.empty()) {
        if (!pendingComponents.empty()) {
            const uint32_t component = pendingComponents.back();
            pendingComponents.pop_back();
            IComponentModel& model = *m_componentInstances[component];
            const size_t pinCount = model.pins().size();
            for (size_t pin = 0; pin < pinCount; ++pin) {
                const std::optional<uint32_t> next = nodeOfPinUnlocked(component, pin);
                if (!next || *next >= seenNode.size() || seenNode[*next]) continue;
                seenNode[*next] = true;
                if (!heldByRail(*next)) pendingNodes.push_back(*next);
            }
            for (const SignalWireDefinition& wire : m_signalWires) {
                const uint32_t other = wire.sourceComponent == component ? wire.targetComponent
                                     : wire.targetComponent == component ? wire.sourceComponent : UINT32_MAX;
                if (other == UINT32_MAX) continue;
                if (isMcu(other)) {
                    if (reachesMcu(other)) return true;
                    continue; // um MCU leva a mudanca adiante so' pelo firmware dele
                }
                if (reachComponent(other)) return true;
            }
            continue;
        }
        const uint32_t node = pendingNodes.back();
        pendingNodes.pop_back();
        for (const simulation::NodePinRef& ref : m_topology.pinRefsByNode[node]) {
            if (ref.componentIndex == mcuIndex && ref.localPinIndex == localPinIndex) continue;
            if (ref.componentIndex >= m_componentInstances.size() || !m_componentInstances[ref.componentIndex]) return true;
            IComponentModel& other = *m_componentInstances[ref.componentIndex];
            const std::string_view typeId = other.typeId();
            if (other.isGroundReference() || typeId == "sources.rail" || typeId == "connectors.tunnel") continue;
            if (isMcu(ref.componentIndex)) {
                if (reachesMcu(ref.componentIndex)) return true;
                continue; // um MCU leva a mudança adiante só pelo firmware dele
            }
            if (other.samplesWires(ref.localPinIndex)) continue;
            if (reachComponent(ref.componentIndex)) return true;
        }
    }
    return false;
}

std::vector<std::pair<uint32_t, uint32_t>> SimulationSession::mcuPinUartLinkUnlocked(uint32_t mcuIndex, size_t localPinIndex) const {
    std::vector<std::pair<uint32_t, uint32_t>> targets;
    const std::optional<uint32_t> node = nodeOfPinUnlocked(mcuIndex, localPinIndex);
    if (!node || *node >= m_topology.pinRefsByNode.size()) return targets;
    for (const simulation::NodePinRef& ref : m_topology.pinRefsByNode[*node]) {
        if (ref.componentIndex == mcuIndex && ref.localPinIndex == localPinIndex) continue;
        if (ref.componentIndex >= m_componentInstances.size() || !m_componentInstances[ref.componentIndex]) return {};
        IComponentModel& other = *m_componentInstances[ref.componentIndex];
        if (std::string_view(other.typeId()) == "connectors.tunnel") continue;
        if (ref.componentIndex == mcuIndex) return {}; // outro pino do mesmo MCU: o laco dentro dele (fase B)
        if (std::find(m_mcuComponentIndices.begin(), m_mcuComponentIndices.end(), ref.componentIndex) != m_mcuComponentIndices.end()) {
            targets.emplace_back(ref.componentIndex, static_cast<uint32_t>(ref.localPinIndex));
            continue;
        }
        if (other.samplesWires(ref.localPinIndex)) continue;
        return {}; // terra, trilho, resistor, qualquer outro: o nivel no fio nao e' so' o do transmissor
    }
    return targets;
}

std::optional<uint32_t> SimulationSession::nodeOfPinUnlocked(uint32_t componentIndex, size_t localPinIndex) const {
    IComponentModel* component = m_componentInstances[componentIndex].get();
    if (!component) return std::nullopt;
    const std::span<Pin> pins = component->pins();
    if (localPinIndex >= pins.size()) return std::nullopt;
    const auto& slots = m_netlist.pinSlotsOf(componentIndex);
    const auto slot = slots.find(pins[localPinIndex].id);
    if (slot == slots.end() || slot->second >= m_topology.slotToNode.size()) return std::nullopt;
    const uint32_t node = m_topology.slotToNode[slot->second];
    if (node >= m_topology.pinRefsByNode.size()) return std::nullopt;
    return node;
}

bool SimulationSession::nodeInPauseConditionUnlocked(uint32_t node) const {
    for (const auto& [ownerId, condition] : m_pauseConditions) {
        (void)ownerId;
        for (const auto& [reference, route] : condition.signalRoutes) {
            (void)reference;
            if (std::find(route.nodeIndices.begin(), route.nodeIndices.end(), node) != route.nodeIndices.end()) return true;
        }
    }
    return false;
}

bool SimulationSession::mcuPinConnectedUnlocked(uint32_t mcuIndex, size_t localPinIndex) const {
    const std::optional<uint32_t> node = nodeOfPinUnlocked(mcuIndex, localPinIndex);
    if (!node) return true;
    // Túnel só encaminha o nó (os parceiros de mesmo nome já estão nele): sozinho não liga nada.
    for (const simulation::NodePinRef& ref : m_topology.pinRefsByNode[*node]) {
        if (ref.componentIndex == mcuIndex && ref.localPinIndex == localPinIndex) continue;
        if (ref.componentIndex >= m_componentInstances.size() || !m_componentInstances[ref.componentIndex]) return true;
        if (std::string_view(m_componentInstances[ref.componentIndex]->typeId()) != "connectors.tunnel") return true;
    }
    return false;
}

bool SimulationSession::pinHeldByRailsUnlocked(uint32_t componentIndex, size_t localPinIndex, bool alone) const {
    const std::optional<uint32_t> node = nodeOfPinUnlocked(componentIndex, localPinIndex);
    if (!node) return true;
    return std::all_of(m_topology.pinRefsByNode[*node].begin(), m_topology.pinRefsByNode[*node].end(),
                       [&](const simulation::NodePinRef& ref) {
                           if (ref.componentIndex == componentIndex) return !alone || ref.localPinIndex == localPinIndex;
                           const IComponentModel* other = ref.componentIndex < m_componentInstances.size()
                                                              ? m_componentInstances[ref.componentIndex].get() : nullptr;
                           if (!other || other->isGroundReference()) return true;
                           const std::string_view typeId = other->typeId();
                           return typeId == "sources.rail" || typeId == "connectors.tunnel"; // o túnel só encaminha o nó
                       });
}

std::vector<SimulationSession::SpiBytePair> SimulationSession::mcuSpiBytePairsUnlocked(uint32_t mcuIndex) const {
    std::vector<SpiBytePair> pairs;
    const auto nodeOf = [this](uint32_t componentIndex, size_t localPinIndex) {
        return nodeOfPinUnlocked(componentIndex, localPinIndex);
    };
    // Os outros pinos do nó: só túneis, resistores, instrumentos e o pino `role` (clock ou dado) de
    // escravos SPI que aceitam bytes. Devolve esses escravos, ou nullopt se houver qualquer outra coisa.
    const auto spiSlavesOn = [this](uint32_t node, uint32_t mcuIndex, size_t mcuPin, bool clockRole)
        -> std::optional<std::vector<uint32_t>> {
        if (nodeInPauseConditionUnlocked(node)) return std::nullopt;
        std::vector<uint32_t> slaves;
        for (const simulation::NodePinRef& ref : m_topology.pinRefsByNode[node]) {
            if (ref.componentIndex == mcuIndex && ref.localPinIndex == mcuPin) continue;
            IComponentModel* other = ref.componentIndex < m_componentInstances.size()
                                         ? m_componentInstances[ref.componentIndex].get() : nullptr;
            if (!other) return std::nullopt;
            if (isI2cFastPathTransparentUnlocked(*other) || other->samplesWires(ref.localPinIndex)) continue;
            const std::optional<IComponentModel::SpiInputPins> spi = other->spiInputPins();
            if (!spi || ref.localPinIndex != (clockRole ? spi->clock : spi->data)) return std::nullopt;
            slaves.push_back(ref.componentIndex);
        }
        std::sort(slaves.begin(), slaves.end());
        return slaves;
    };
    auto* mcu = static_cast<mcu::McuComponent*>(m_componentInstances[mcuIndex].get());
    const size_t pinCount = mcu->pins().size();
    for (size_t clockPin = 0; clockPin < pinCount; ++clockPin) {
        const std::optional<uint32_t> clockNode = nodeOf(mcuIndex, clockPin);
        if (!clockNode) continue;
        const std::optional<std::vector<uint32_t>> slaves = spiSlavesOn(*clockNode, mcuIndex, clockPin, true);
        if (!slaves || slaves->empty()) continue;
        // Todos os escravos com o pino de dado num mesmo nó, que só liga um pino deste MCU e eles.
        std::optional<uint32_t> dataNode;
        bool sameDataNode = true;
        for (uint32_t slave : *slaves) {
            const std::optional<uint32_t> node = nodeOf(slave, m_componentInstances[slave]->spiInputPins()->data);
            if (!node || (dataNode && *node != *dataNode)) { sameDataNode = false; break; }
            dataNode = node;
        }
        if (!sameDataNode || !dataNode || *dataNode == *clockNode) continue;
        std::optional<size_t> dataPin;
        bool onlyOneMcuPin = true;
        for (const simulation::NodePinRef& ref : m_topology.pinRefsByNode[*dataNode]) {
            if (ref.componentIndex != mcuIndex) continue;
            if (dataPin) { onlyOneMcuPin = false; break; }
            dataPin = ref.localPinIndex;
        }
        if (!onlyOneMcuPin || !dataPin) continue;
        const std::optional<std::vector<uint32_t>> dataSlaves = spiSlavesOn(*dataNode, mcuIndex, *dataPin, false);
        if (!dataSlaves || *dataSlaves != *slaves) continue;

        // Se os escravos expõem MISO, o nó precisa ser exatamente o MISO do mesmo barramento e
        // não pode ter instrumento/carga funcional: o fast path não produz as oito bordas q7.
        std::optional<uint32_t> misoNode;
        uint32_t misoPinIndex = UINT32_MAX;
        bool anyMiso = false, allMiso = true;
        std::vector<std::pair<uint32_t, uint32_t>> misoOutputs;
        struct SpiObservedOutput { uint32_t device; uint32_t pin; uint32_t node; };
        std::vector<SpiObservedOutput> observedOutputs;
        for (uint32_t slave : *slaves) {
            const auto output = m_componentInstances[slave]->spiOutputPin();
            if (!output) { allMiso = false; continue; }
            anyMiso = true;
            const auto node = nodeOf(slave, *output);
            if (!node) { allMiso = false; break; }
            misoOutputs.emplace_back(slave, *node);
            for (uint32_t outputPin : m_componentInstances[slave]->spiOutputPins()) {
                const auto outputNode = nodeOf(slave, outputPin);
                if (!outputNode) { allMiso = false; break; }
                observedOutputs.push_back(SpiObservedOutput{slave, outputPin, *outputNode});
            }
            if (!allMiso) break;
        }
        if (anyMiso && !allMiso) continue;
        if (anyMiso) {
            std::optional<size_t> misoPin;
            bool oneMcuPin = true;
            for (const simulation::NodePinRef& ref : m_topology.pinRefsByNode[misoOutputs.front().second]) {
                if (ref.componentIndex != mcuIndex) continue;
                if (misoPin) { oneMcuPin = false; break; }
                misoPin = ref.localPinIndex;
            }
            if (!oneMcuPin || !misoPin) continue;
            misoPinIndex = static_cast<uint32_t>(*misoPin);
            misoNode = nodeOf(mcuIndex, *misoPin);
            if (!misoNode) continue;
            bool eligible = true;
            for (const auto& [slave, node] : misoOutputs) {
                (void)slave;
                if (node != *misoNode) { eligible = false; break; }
            }
            for (const SpiObservedOutput& output : observedOutputs) {
                for (const simulation::NodePinRef& ref : m_topology.pinRefsByNode[output.node]) {
                    if (ref.componentIndex == output.device && ref.localPinIndex == output.pin) continue;
                    if (output.node == *misoNode && ref.componentIndex == mcuIndex && ref.localPinIndex == *misoPin)
                        continue;
                    IComponentModel* other = ref.componentIndex < m_componentInstances.size()
                                                 ? m_componentInstances[ref.componentIndex].get() : nullptr;
                    if (!other) { eligible = false; break; }
                    const std::string_view type = other->typeId();
                    if (type != "passive.resistor" && type != "connectors.tunnel") { eligible = false; break; }
                }
                if (!eligible) break;
            }
            if (!eligible) continue;
        }
        SpiBytePair pair{static_cast<uint32_t>(clockPin), static_cast<uint32_t>(*dataPin), misoPinIndex,
                         misoNode.value_or(UINT32_MAX), {}};
        for (uint32_t slave : *slaves) {
            const IComponentModel& device = *m_componentInstances[slave];
            pair.slaves.push_back({slave, device.spiOutputPin().has_value(), device.spiBytesMoveOutputs()});
            pair.answers = pair.answers || pair.slaves.back().answers;
        }
        pairs.push_back(std::move(pair));
    }
    return pairs;
}

const SimulationSession::WireLine& SimulationSession::wireLineUnlocked(uint32_t mcuIndex, uint32_t clockPin,
                                                                     uint32_t dataPin, uint32_t framePin) {
    for (const std::unique_ptr<WireLine>& line : m_wireLines)
        if (line->mcuIndex == mcuIndex && line->clockPin == clockPin && line->dataPin == dataPin &&
            line->framePin == framePin) return *line;
    auto line = std::make_unique<WireLine>();
    line->mcuIndex = mcuIndex;
    line->clockPin = clockPin;
    line->dataPin = dataPin;
    line->framePin = framePin;
    if (const auto pairs = m_spiBytePairs.find(mcuIndex); framePin == LSDN_SPI_WIRE_NO_PIN && pairs != m_spiBytePairs.end()) {
        for (const SpiBytePair& pair : pairs->second)
            if (pair.clockPin == clockPin && pair.dataPin == dataPin) line->pair = &pair;
    }
    using Taps = std::vector<IComponentModel::WireTap> WireLine::Sampler::*;
    const auto tap = [&](uint32_t component, Taps taps, IComponentModel::WireTap at) {
        auto it = std::find_if(line->samplers.begin(), line->samplers.end(),
                               [&](const WireLine::Sampler& sampler) { return sampler.component == component; });
        if (it == line->samplers.end())
            it = line->samplers.insert(line->samplers.end(), WireLine::Sampler{component, {}, {}});
        ((*it).*taps).push_back(at);
    };
    const auto tapNode = [&](const std::optional<uint32_t>& node, Taps taps) {
        if (!node) return;
        for (const simulation::SignalPlan::Subscriber& subscriber : m_runtimeState.resolvedSignalSubscribers) {
            for (uint32_t channel = 0; channel < subscriber.channels.size(); ++channel) {
                const std::vector<uint32_t>& nodes = subscriber.channels[channel].nodeIndices;
                for (uint32_t bit = 0; bit < nodes.size(); ++bit)
                    if (nodes[bit] == *node) tap(subscriber.componentIndex, taps, {channel, bit});
            }
        }
        for (const simulation::NodePinRef& ref : m_topology.pinRefsByNode[*node]) {
            if (ref.componentIndex == mcuIndex || !m_componentInstances[ref.componentIndex] ||
                !m_componentInstances[ref.componentIndex]->samplesWires(ref.localPinIndex) ||
                std::binary_search(m_signalSubscribers.begin(), m_signalSubscribers.end(), ref.componentIndex)) continue;
            tap(ref.componentIndex, taps, {ref.localPinIndex, 0});
        }
    };
    tapNode(nodeOfPinUnlocked(mcuIndex, clockPin), &WireLine::Sampler::clockTaps);
    tapNode(nodeOfPinUnlocked(mcuIndex, dataPin), &WireLine::Sampler::dataTaps);
    if (framePin != LSDN_SPI_WIRE_NO_PIN) tapNode(nodeOfPinUnlocked(mcuIndex, framePin), &WireLine::Sampler::frameTaps);
    m_wireLines.push_back(std::move(line));
    return *m_wireLines.back();
}

void SimulationSession::feedWireSamplersUnlocked(const WireLine& line, std::span<const IComponentModel::WireLevels> levels) {
    for (const WireLine::Sampler& sampler : line.samplers) {
        if (sampler.component >= m_componentInstances.size() || !m_componentInstances[sampler.component]) continue;
        m_componentInstances[sampler.component]->onWireLevels(IComponentModel::WireSignals{
            levels, sampler.clockTaps, sampler.dataTaps, mcu::McuComponent::driveHighVolts(), sampler.frameTaps});
    }
}

// Os instantes do fio são arredondados a 1 ns, e o despertar que fecha um bloco também: a última borda dele
// conta como passada quando o Core chega a 1 ns dela.
void SimulationSession::advanceSpiWireUnlocked(uint32_t mcuIndex, mcu::McuSpiWire& wire, uint64_t untilNs,
                                               mcu::WireMoment moment,
                                               std::vector<std::pair<uint32_t, uint8_t>>& misoReplies) {
    const uint64_t horizonNs = untilNs + 1;
    const SpiBytePair* reached = nullptr;
    const auto markSlaves = [&] {
        if (!reached) return;
        for (const SpiBytePair::Slave& slave : reached->slaves) {
            if (!slave.drives) continue;
            if (moment == mcu::WireMoment::Event) m_scheduler.markDirty(slave.component);
            else m_scheduler.dirtySet().insert(slave.component);
        }
    };
    const auto due = [&](const LsdnSpiWireByte& byte) {
        return mcu::spiWireEdgeNs(byte, mcu::spiWireLastSampling(byte)) <= horizonNs;
    };
    for (; wire.delivered < wire.bytes.size(); ++wire.delivered) {
        const LsdnSpiWireByte& byte = wire.bytes[wire.delivered];
        if (!due(byte)) break;
        const SpiBytePair* pair =
            wireLineUnlocked(mcuIndex, byte.clock_pin, byte.data_pin, mcu::spiWireFramePin(byte)).pair; // I2S: nenhum
        if (!pair) continue;
        if (pair != reached) {
            markSlaves();
            reached = pair;
        }
        if (!pair->answers) {
            // Ninguem responde no MISO: os bytes seguidos deste par vao de uma vez a cada escravo (writeSpiBytes).
            m_spiBlock.clear();
            size_t next = wire.delivered;
            for (; next < wire.bytes.size(); ++next) {
                const LsdnSpiWireByte& other = wire.bytes[next];
                if (other.clock_pin != byte.clock_pin || other.data_pin != byte.data_pin ||
                    (other.flags & LSDN_SPI_WIRE_FRAME) != 0 || !due(other)) break;
                m_spiBlock.push_back(other.byte);
            }
            for (const SpiBytePair::Slave& slave : pair->slaves)
                if (slave.component < m_componentInstances.size() && m_componentInstances[slave.component])
                    m_componentInstances[slave.component]->writeSpiBytes(m_spiBlock);
            wire.delivered = next - 1;
            continue;
        }
        uint8_t miso = 0xFF;
        bool hasMiso = false;
        for (const SpiBytePair::Slave& slave : pair->slaves) {
            if (slave.component >= m_componentInstances.size() || !m_componentInstances[slave.component]) continue;
            const uint8_t response = m_componentInstances[slave.component]->exchangeSpiByte(byte.byte);
            if (slave.answers) {
                miso &= response;
                hasMiso = true;
            }
        }
        if (hasMiso && (byte.flags & LSDN_SPI_WIRE_CAPTURE) != 0) misoReplies.emplace_back(byte.rx_seq, miso);
    }
    markSlaves();

    if (moment == mcu::WireMoment::AcceptedStep) showSpiWireUnlocked(mcuIndex, wire, untilNs);

    size_t done = 0;
    while (done < wire.delivered && mcu::spiWireEdgeNs(wire.bytes[done], 2u * wire.bytes[done].bits) <= horizonNs &&
           (done < wire.sampledByte ||
            wireLineUnlocked(mcuIndex, wire.bytes[done].clock_pin, wire.bytes[done].data_pin,
                             mcu::spiWireFramePin(wire.bytes[done])).samplers.empty())) ++done;
    if (done != 0) {
        wire.bytes.erase(wire.bytes.begin(), wire.bytes.begin() + static_cast<std::ptrdiff_t>(done));
        wire.delivered -= done;
        if (done > wire.sampledByte) wire.sampledEdge = 0;
        wire.sampledByte -= std::min(done, wire.sampledByte);
    }

    if (moment == mcu::WireMoment::AcceptedStep && wire.shown && wire.bytes.empty()) {
        feedWireSamplersUnlocked(wireLineUnlocked(mcuIndex, wire.shownClockPin, wire.shownDataPin, wire.shownFramePin), {});
        wire.shown = false;
    }
}

void SimulationSession::showSpiWireUnlocked(uint32_t mcuIndex, mcu::McuSpiWire& wire, uint64_t untilNs) {
    const WireLine* line = nullptr; // a de m_wireLevels
    const auto flush = [&] {
        if (line && !m_wireLevels.empty()) feedWireSamplersUnlocked(*line, m_wireLevels);
        m_wireLevels.clear();
    };
    m_wireLevels.clear();
    for (; wire.sampledByte < wire.bytes.size(); ++wire.sampledByte, wire.sampledEdge = 0) {
        const LsdnSpiWireByte& byte = wire.bytes[wire.sampledByte];
        const uint32_t lastEdge = 2u * byte.bits;
        const uint32_t framePin = mcu::spiWireFramePin(byte);
        const WireLine& current = wireLineUnlocked(mcuIndex, byte.clock_pin, byte.data_pin, framePin);
        if (current.samplers.empty()) {
            if (mcu::spiWireEdgeNs(byte, lastEdge) > untilNs + 1) break;
            continue;
        }
        if (mcu::spiWireEdgeNs(byte, wire.sampledEdge) > untilNs + 1) break;
        if (&current != line) {
            flush();
            if (wire.shown && (wire.shownClockPin != byte.clock_pin || wire.shownDataPin != byte.data_pin ||
                               wire.shownFramePin != framePin))
                feedWireSamplersUnlocked(
                    wireLineUnlocked(mcuIndex, wire.shownClockPin, wire.shownDataPin, wire.shownFramePin), {});
            line = &current;
            wire.shown = true;
            wire.shownClockPin = byte.clock_pin;
            wire.shownDataPin = byte.data_pin;
            wire.shownFramePin = framePin;
        }
        const bool idleClock = (byte.flags & LSDN_SPI_WIRE_CPOL) != 0;
        const bool clocked = (byte.flags & LSDN_SPI_WIRE_NO_CLOCK) == 0;
        // Com CPHA cada bit é posto na primeira borda de SCK dele; sem, no início do pedaço e em cada segunda.
        const uint32_t cpha = (byte.flags & LSDN_SPI_WIRE_CPHA) != 0 ? 1u : 0u;
        for (; wire.sampledEdge <= lastEdge; ++wire.sampledEdge) {
            const uint32_t edge = wire.sampledEdge;
            const uint64_t atNs = mcu::spiWireEdgeNs(byte, edge);
            if (atNs > untilNs + 1) break;
            if (edge >= cpha) {
                const uint32_t bit = std::min<uint32_t>((edge - cpha) / 2u, byte.bits - 1u);
                wire.dataLevel = ((byte.byte >> (7u - bit)) & 1u) != 0;
            }
            const IComponentModel::WireLevels level{
                std::min(atNs, untilNs), clocked && (edge & 1u) != 0 ? !idleClock : idleClock, wire.dataLevel,
                (byte.flags & LSDN_SPI_WIRE_FRAME_HIGH) != 0}; // o WS vale o pedaço inteiro
            // O fim de um pedaço e o começo do seguinte são o mesmo instante: um nível só.
            if (!m_wireLevels.empty() && m_wireLevels.back().timestampNs == level.timestampNs) m_wireLevels.back() = level;
            else m_wireLevels.push_back(level);
        }
        if (wire.sampledEdge <= lastEdge) break;
    }
    flush();
}

void SimulationSession::refreshMcuPinTransitionObserversUnlocked() {
    const char* mode = std::getenv("LASECSIMUL_UART_TX_FRAME_MODE");
    const bool forceBitLevel = mode && std::string_view(mode) == "bit";
    // LASECSIMUL_SPI_BYTE_MODE=bit: todo SPI bit a bit, com bordas (diagnóstico).
    const char* spiMode = std::getenv("LASECSIMUL_SPI_BYTE_MODE");
    const bool spiBitLevel = spiMode && std::string_view(spiMode) == "bit";
    m_mcuObserversDirty = false;
// Experimental: LASECSIMUL_UART_LINK=1 habilita a entrega antecipada (aceite diferencial pendente).
    const char* linkMode = std::getenv("LASECSIMUL_UART_LINK");
    const bool uartLinks = !forceBitLevel && linkMode && std::string_view(linkMode) == "1";
    // Os instrumentos voltam ao nó; um bloco que esteja no fio os toma de novo, já pelas linhas novas.
    for (const std::unique_ptr<WireLine>& line : m_wireLines) feedWireSamplersUnlocked(*line, {});
    m_wireLines.clear();
    m_spiBytePairs.clear();
    m_i2cBuses.clear();
    for (uint32_t mcuIndex : m_mcuComponentIndices) {
        auto* mcu = static_cast<mcu::McuComponent*>(m_componentInstances[mcuIndex].get());
        for (uint32_t bus = 0; bus < LASEC_AT_I2C_BUSES; ++bus) mcu->setI2cAcceptance(bus, 0); // a próxima transferência refaz
        const size_t pinCount = mcu->pins().size();
        for (size_t pin = 0; pin < pinCount; ++pin) {
            const PinObservation observation = mcuPinTransitionsObservedUnlocked(mcuIndex, pin);
            mcu->setPinTransitionsObserved(pin, forceBitLevel || (spiBitLevel && observation == PinObservation::Sampled)
                                                    ? PinObservation::Edges : observation);
            mcu->setPinConnected(pin, mcuPinConnectedUnlocked(mcuIndex, pin));
            mcu->setPinSteady(pin, pinHeldByRailsUnlocked(mcuIndex, pin, true));
            // bit 0: chega a outro pino deste MCU; bit 1: a um pino de outro (mcu_abi.h 3.12)
            const bool toOther = mcuPinReachesUnlocked(mcuIndex, pin, McuReach::Other);
            mcu->setPinFeedsBack(pin, (mcuPinReachesUnlocked(mcuIndex, pin, McuReach::Self) ? 1 : 0) | (toOther ? 2 : 0));
            mcu->setPinPeerReachable(pin, toOther);
            std::vector<std::pair<mcu::McuComponent*, uint32_t>> receivers;
            if (uartLinks && toOther)
                for (const auto& [component, receiverPin] : mcuPinUartLinkUnlocked(mcuIndex, pin))
                    receivers.emplace_back(static_cast<mcu::McuComponent*>(m_componentInstances[component].get()), receiverPin);
            mcu->setPinUartLink(pin, std::move(receivers));
        }
        // Receptores UART deste MCU, pela mesma regra de tryDrainUartRx (o `rx` no nó de um pino
        // dele): cada um recebe do tap a sua cópia de cada byte.
        std::vector<std::pair<uint32_t, size_t>> uartReceivers;
        for (uint32_t component = 0; component < m_componentInstances.size(); ++component) {
            if (component == mcuIndex || !m_componentInstances[component]) continue;
            const auto& slots = m_netlist.pinSlotsOf(component);
            auto rxIt = slots.find("rx");
            if (rxIt == slots.end()) rxIt = slots.find("RX");
            if (rxIt == slots.end() || rxIt->second >= m_topology.slotToNode.size()) continue;
            const uint32_t node = m_topology.slotToNode[rxIt->second];
            if (node >= m_topology.pinRefsByNode.size()) continue;
            for (const simulation::NodePinRef& ref : m_topology.pinRefsByNode[node]) {
                if (ref.componentIndex == mcuIndex) uartReceivers.emplace_back(component, ref.localPinIndex);
            }
        }
        mcu->setUartTapReceivers(uartReceivers);
        std::vector<SpiBytePair> pairs = spiBitLevel ? std::vector<SpiBytePair>{} : mcuSpiBytePairsUnlocked(mcuIndex);
        std::vector<uint32_t> clockPins, dataPins, misoPins;
        for (const SpiBytePair& pair : pairs) {
            clockPins.push_back(pair.clockPin);
            dataPins.push_back(pair.dataPin);
            misoPins.push_back(pair.misoPin);
        }
        mcu->setSpiBytePairs(std::move(clockPins), std::move(dataPins), std::move(misoPins));
        mcu->setSpiWireHandler([this](uint32_t index, mcu::McuSpiWire& wire, uint64_t untilNs, mcu::WireMoment moment,
                                      std::vector<std::pair<uint32_t, uint8_t>>& misoReplies) {
            advanceSpiWireUnlocked(index, wire, untilNs, moment, misoReplies);
        });
        mcu->setI2cWireHandler([this](uint32_t index, mcu::McuI2cWire& wire, uint64_t untilNs) {
            advanceI2cWireUnlocked(index, wire, untilNs);
        });
        if (!pairs.empty()) m_spiBytePairs[mcuIndex] = std::move(pairs);
    }
}

std::optional<uint64_t> SimulationSession::computeLockstepMcuLimitNs() const {
    std::optional<uint64_t> limit;
    for (uint32_t i : m_mcuComponentIndices) {
        const auto* mcu = static_cast<const mcu::McuComponent*>(m_componentInstances[i].get());
        if (const std::optional<uint64_t> position = mcu->lockstepLimitNs())
            limit = limit ? std::min(*limit, *position) : *position;
    }
    return limit;
}

bool SimulationSession::isI2cFastPathTransparentUnlocked(const IComponentModel& component) {
    // Tipos embutidos cujo comportamento elétrico já é conhecido e não interfere no protocolo I2C
    // (resistor passivo ou um túnel que só encaminha o mesmo nó) -- qualquer
    // OUTRA coisa presente no mesmo nó (capacitor, driver ativo desconhecido, outro dispositivo
    // I2C sem suporte a transferI2c) precisa do caminho elétrico bit-a-bit de verdade, então força
    // fallback (ver resolveI2cTransferUnlocked). Comparação por typeId (não dynamic_cast) porque
    // são tipos embutidos com typeId estável, mesmo padrão já usado alhures neste arquivo.
    // Os instrumentos que só olham o fio (IComponentModel::samplesWires) também não impedem: recebem as
    // bordas reconstruídas (McuI2cWire). Qualquer outro faz a transação rodar eletricamente (no VNEXT_B,
    // pelo motor do adaptador -- McuComponent::startOrQueueVnextBElectricalI2cLocked).
    const std::string_view typeId = component.typeId();
    return typeId == "passive.resistor" || typeId == "connectors.tunnel";
}

const SimulationSession::I2cBus& SimulationSession::i2cBusUnlocked(uint32_t mcuIndex, uint32_t bus, uint32_t dataPin,
                                                                  uint32_t clockPin) {
    auto it = std::find_if(m_i2cBuses.begin(), m_i2cBuses.end(),
                           [&](const I2cBus& known) { return known.mcuIndex == mcuIndex && known.bus == bus; });
    if (it == m_i2cBuses.end()) it = m_i2cBuses.insert(m_i2cBuses.end(), analyzeI2cBusUnlocked(mcuIndex, bus, dataPin, clockPin));
    // Com uma mudança ainda por aplicar (refreshMcuObserversIfNeeded) a análise guardada não vale.
    else if (m_mcuObserversDirty || it->dataPin != dataPin || it->clockPin != clockPin)
        *it = analyzeI2cBusUnlocked(mcuIndex, bus, dataPin, clockPin);
    return *it;
}

SimulationSession::I2cBus SimulationSession::analyzeI2cBusUnlocked(uint32_t mcuIndex, uint32_t bus, uint32_t dataPin,
                                                                   uint32_t clockPin) const {
    I2cBus found;
    found.mcuIndex = mcuIndex;
    found.bus = bus;
    found.dataPin = dataPin;
    found.clockPin = clockPin;
    const auto needsEdges = [&](const char* why, const IComponentModel* component = nullptr) {
        found.obstacle = why;
        found.obstacleAt = component;
        return found;
    };
    // LASECSIMUL_I2C_TRANSFER_MODE=bit: toda transação no circuito, borda por borda (diagnóstico).
    static const bool bitLevel = [] {
        const char* value = std::getenv("LASECSIMUL_I2C_TRANSFER_MODE");
        return value && std::string_view(value) == "bit";
    }();
    if (bitLevel) return needsEdges("modo bit a bit");
    const std::optional<uint32_t> sdaNode = nodeOfPinUnlocked(mcuIndex, dataPin);
    const std::optional<uint32_t> sclNode = nodeOfPinUnlocked(mcuIndex, clockPin);
    if (!sdaNode || !sclNode) return needsEdges("nó SDA/SCL ausente");
    for (const uint32_t node : {*sdaNode, *sclNode}) {
        if (nodeInPauseConditionUnlocked(node)) return needsEdges("condição de pausa no barramento");
        // Um instrumento de aquisição não precisa de fio no nó: o canal dele pode citar o pino ou o túnel.
        for (const simulation::SignalPlan::Subscriber& subscriber : m_runtimeState.resolvedSignalSubscribers) {
            const bool onNode = std::any_of(subscriber.channels.begin(), subscriber.channels.end(), [&](const auto& route) {
                return std::find(route.nodeIndices.begin(), route.nodeIndices.end(), node) != route.nodeIndices.end();
            });
            if (!onNode) continue;
            const IComponentModel* instrument = m_componentInstances[subscriber.componentIndex].get();
            if (!instrument || !instrument->samplesWires(0)) return needsEdges("assinante de sinal no barramento", instrument);
            found.sampled = true;
        }
    }
    // Outro pino do mesmo chip no fio (dois I2C dele ligados entre si, um pino que lê a linha) só vê o que passa no circuito.
    const auto ownPin = [&](uint32_t node, uint32_t busPin) {
        return std::any_of(m_topology.pinRefsByNode[node].begin(), m_topology.pinRefsByNode[node].end(),
                           [&](const simulation::NodePinRef& ref) { return ref.componentIndex == mcuIndex && ref.localPinIndex != busPin; });
    };
    if (ownPin(*sdaNode, dataPin) || ownPin(*sclNode, clockPin)) return needsEdges("outro pino do MCU no barramento");
    const auto present = [&](const simulation::NodePinRef& ref) -> IComponentModel* {
        return ref.componentIndex == mcuIndex || ref.componentIndex >= m_componentInstances.size()
                   ? nullptr : m_componentInstances[ref.componentIndex].get();
    };
    for (const simulation::NodePinRef& ref : m_topology.pinRefsByNode[*sdaNode]) {
        IComponentModel* candidate = present(ref);
        if (!candidate) continue;
        if (candidate->supportsI2cTransfer()) {
            const auto candidateSda = candidate->i2cPinIndex(true);
            const auto candidateScl = candidate->i2cPinIndex(false);
            if (!candidateSda || !candidateScl || ref.localPinIndex != *candidateSda)
                return needsEdges("pinos I2C do alvo incompatíveis", candidate);
            const bool sclMatches = std::any_of(
                m_topology.pinRefsByNode[*sclNode].begin(), m_topology.pinRefsByNode[*sclNode].end(),
                [&](const simulation::NodePinRef& sclRef) {
                    return sclRef.componentIndex == ref.componentIndex && sclRef.localPinIndex == *candidateScl;
                });
            if (!sclMatches) return needsEdges("SCL do alvo não está no mesmo barramento", candidate);
            if (std::find(found.targets.begin(), found.targets.end(), ref.componentIndex) == found.targets.end())
                found.targets.push_back(ref.componentIndex);
        } else if (candidate->samplesWires(ref.localPinIndex)) {
            found.sampled = true;
        } else if (!isI2cFastPathTransparentUnlocked(*candidate)) {
            return needsEdges("componente opaco em SDA", candidate);
        }
    }
    for (const simulation::NodePinRef& ref : m_topology.pinRefsByNode[*sclNode]) {
        IComponentModel* candidate = present(ref);
        if (!candidate) continue;
        if (candidate->supportsI2cTransfer()) {
            const auto candidateScl = candidate->i2cPinIndex(false);
            if (!candidateScl || ref.localPinIndex != *candidateScl ||
                std::find(found.targets.begin(), found.targets.end(), ref.componentIndex) == found.targets.end())
                return needsEdges("alvo I2C inesperado em SCL", candidate);
        } else if (candidate->samplesWires(ref.localPinIndex)) {
            found.sampled = true;
        } else if (!isI2cFastPathTransparentUnlocked(*candidate)) {
            return needsEdges("componente opaco em SCL", candidate);
        }
    }
    // Um pino de endereço (A0-A2 de uma memória) solto, no terra ou num trilho não muda: o que o alvo responde vem só
    // do que o MCU lhe mandou, e o Core pode responder antes de o relógio chegar ao passo.
    found.alone = !found.targets.empty() && std::all_of(found.targets.begin(), found.targets.end(), [&](uint32_t target) {
        IComponentModel* device = m_componentInstances[target].get();
        if (!device || !device->i2cAnswersAlone()) return false;
        const std::optional<uint32_t> sda = device->i2cPinIndex(true), scl = device->i2cPinIndex(false);
        for (uint32_t pin = 0; pin < device->pins().size(); ++pin)
            if (pin != sda && pin != scl && !pinHeldByRailsUnlocked(target, pin, false)) return false;
        return true;
    });
    return found;
}

uint64_t SimulationSession::i2cAcceptanceUnlocked(const I2cBus& wires) const {
    // LASECSIMUL_I2C_TRANSFER_MODE=reply: o MCU espera a resposta de cada transferência (diagnóstico).
    static const bool everyReply = [] {
        const char* value = std::getenv("LASECSIMUL_I2C_TRANSFER_MODE");
        return value && std::string_view(value) == "reply";
    }();
    if (everyReply || wires.obstacle || wires.targets.size() > 7) return 0;
    // Responder antes do relógio só vale com outro MCU na simulação: o relógio do Core é o do mais atrasado deles, e a
    // resposta esperava por ele. Com um só, o relógio é o dele e a resposta vem no instante do passo, com a placa parada
    // (sem girar no registrador de estado nesse meio tempo): medido, 1 placa 1,004x (pior segundo 0,998) contra 1,000x
    // (0,952) respondendo antes. LASECSIMUL_I2C_EARLY=0: nunca; =1: também com um MCU só (diagnóstico).
    static const int early = [] {
        const char* value = std::getenv("LASECSIMUL_I2C_EARLY");
        return !value ? -1 : std::string_view(value) == "0" ? 0 : 1;
    }();
    const bool answerEarly = wires.alone && (early > 0 || (early < 0 && m_mcuComponentIndices.size() > 1));
    uint64_t word = LASEC_AT_I2C_DIRECT | LASEC_AT_I2C_OTHERS_NACK |
                    (wires.sampled ? LASEC_AT_I2C_WATCHED : answerEarly ? LASEC_AT_I2C_EARLY : 0u);
    unsigned slot = 1;
    for (const uint32_t index : wires.targets) {
        const std::optional<uint8_t> address = m_componentInstances[index]->i2cWriteAddress();
        if (!address) return 0;
        word |= static_cast<uint64_t>(0x80u | (*address & 0x7Fu)) << (8u * slot++);
    }
    return word;
}

void SimulationSession::advanceI2cWireUnlocked(uint32_t mcuIndex, mcu::McuI2cWire& wire, uint64_t untilNs) {
    const auto begin = wire.levels.begin() + static_cast<std::ptrdiff_t>(wire.next);
    const auto end = std::upper_bound(begin, wire.levels.end(), untilNs,
                                      [](uint64_t ns, const IComponentModel::WireLevels& level) { return ns < level.timestampNs; });
    if (begin != end) {
        feedWireSamplersUnlocked(wireLineUnlocked(mcuIndex, wire.clockPin, wire.dataPin),
                                 std::span<const IComponentModel::WireLevels>(&*begin, static_cast<size_t>(end - begin)));
        wire.shown = true;
        wire.next += static_cast<size_t>(end - begin);
    }
    if (wire.next != wire.levels.size()) return;
    wire.levels.clear();
    wire.next = 0;
    if (!wire.shown || wire.held) return;
    feedWireSamplersUnlocked(wireLineUnlocked(mcuIndex, wire.clockPin, wire.dataPin), {});
    wire.shown = false;
}

I2cTransferResult SimulationSession::resolveI2cTransferUnlocked(uint32_t mcuIndex, uint32_t bus,
                                                                 const I2cTransfer& transfer) {
    auto& causalTrace = lasecsimul::trace::Recorder::instance();
    // The arena sequence is the protocol identity.  Do not substitute the
    // recorder's process-local counter: it cannot distinguish relaunches,
    // MCUs, or sessions.
    const uint64_t traceTransaction = causalTrace.currentI2cRequest();
    causalTrace.record(lasecsimul::trace::EventType::I2cEnter, traceTransaction, 0,
                       m_scheduler.nowNs(), transfer.txSize);
    I2cTransferResult fallback{};
    static const bool traceI2c = [] { // uma vez: getenv varre o ambiente a cada chamada
        const char* value = std::getenv("LASECSIMUL_I2C_FASTPATH_TRACE");
        return value && *value && std::string_view(value) != "0";
    }();
    if (traceI2c) {
        const auto wallUs = std::chrono::duration_cast<std::chrono::microseconds>(
                                 std::chrono::steady_clock::now().time_since_epoch())
                                 .count();
        std::fprintf(stderr, "[LasecSimul][I2C fast-path] enter wallUs=%lld\n", static_cast<long long>(wallUs));
    }
    const auto traceFallback = [&](const char* reason, const IComponentModel* component = nullptr) {
        if (traceI2c) std::fprintf(stderr, "[LasecSimul][I2C fast-path] fallback: %s%s%s\n", reason,
                                  component ? " type=" : "", component ? component->typeId() : "");
        return fallback;
    };
    if (mcuIndex >= m_componentInstances.size() || !m_componentInstances[mcuIndex]) return traceFallback("MCU inválido");
    auto* mcuComponent = dynamic_cast<mcu::McuComponent*>(m_componentInstances[mcuIndex].get());
    if (!mcuComponent) return traceFallback("componente não é MCU");

    const auto sdaPinIndex = mcuComponent->resolveI2cPinIndex(bus, true);
    const auto sclPinIndex = mcuComponent->resolveI2cPinIndex(bus, false);
    const std::span<Pin> mcuPins = mcuComponent->pins();
    if (!sdaPinIndex || !sclPinIndex || *sdaPinIndex >= mcuPins.size() || *sclPinIndex >= mcuPins.size()) {
        return traceFallback("adaptador não resolveu SDA/SCL");
    }

    const I2cBus& wires = i2cBusUnlocked(mcuIndex, bus, *sdaPinIndex, *sclPinIndex);
    const auto onCircuit = [&](const char* reason, const IComponentModel* component) {
        mcuComponent->i2cWireToFill(bus).cut(m_scheduler.nowNs()); // os instrumentos voltam ao nó
        mcuComponent->setI2cAcceptance(bus, 0);
        return traceFallback(reason, component);
    };
    if (wires.obstacle) return onCircuit(wires.obstacle, wires.obstacleAt);
    // Antes da resposta: com ela o QEMU já conta com o que as próximas respondem.
    mcuComponent->setI2cAcceptance(bus, i2cAcceptanceUnlocked(wires));
    // As bordas que os instrumentos veem (os pinos do MCU ficam soltos: o circuito não participa).
    const auto onWire = [&](const I2cTransferResult& result) {
        if (!wires.sampled) return;
        mcu::McuI2cWire& wire = mcuComponent->i2cWireToFill(bus);
        if (wire.clockPin != wires.clockPin || wire.dataPin != wires.dataPin) {
            if (wire.shown) feedWireSamplersUnlocked(wireLineUnlocked(mcuIndex, wire.clockPin, wire.dataPin), {});
            wire = {};
            wire.clockPin = wires.clockPin;
            wire.dataPin = wires.dataPin;
        }
        wire.append(transfer, result, transfer.wireStop, transfer.lastReadNack, m_scheduler.nowNs());
    };

    if (transfer.startOnly) {
        I2cTransferResult started{};
        started.handled = started.addressAck = true;
        onWire(started);
        return started;
    }
    if (wires.targets.empty()) {
        I2cTransferResult nack{};
        nack.handled = true;
        nack.firstNack = 0;
        if (traceI2c) std::fprintf(stderr, "[LasecSimul][I2C fast-path] no-target sdaPin=%u sclPin=%u addr=0x%02x\n",
                                   *sdaPinIndex, *sclPinIndex, transfer.address);
        onWire(nack);
        return nack;
    }

    I2cTransferResult combined{};
    combined.handled = true;
    combined.firstNack = UINT32_MAX;
    uint32_t readResponders = 0;
    for (uint32_t index : wires.targets) {
        IComponentModel* target = m_componentInstances[index].get();
        const I2cTransferResult result = target->transferI2c(transfer);
        if (!result.handled) return onCircuit("plugin recusou transferência", target);
        if (!result.addressAck) continue;
        combined.addressAck = true;
        combined.firstNack = std::min(combined.firstNack, result.firstNack);
        combined.stretchNs = std::max(combined.stretchNs, result.stretchNs);
        if (transfer.read) {
            ++readResponders;
            combined.rxSize = result.rxSize;
        }
    }
    if (transfer.read && readResponders > 1) return onCircuit("mais de um alvo respondeu leitura", nullptr);
    if (traceI2c) {
        const auto wallUs = std::chrono::duration_cast<std::chrono::microseconds>(
                                 std::chrono::steady_clock::now().time_since_epoch())
                                 .count();
        std::fprintf(stderr, "[LasecSimul][I2C fast-path] handled wallUs=%lld bus=%u addr=0x%02x tx=%u rx=%u ack=%u\n",
                     static_cast<long long>(wallUs), bus, transfer.address, transfer.txSize, transfer.rxSize,
                     combined.addressAck ? 1u : 0u);
    }
    causalTrace.record(lasecsimul::trace::EventType::I2cHandled, traceTransaction,
                       traceTransaction, m_scheduler.nowNs(), transfer.txSize);
    onWire(combined);
    return combined;
}

void SimulationSession::beginExecutionIfNeeded() {
    if(m_scheduler.hasOwnerWorker() && !m_scheduler.isCurrentThreadWorker()){
        m_scheduler.submitOwnerTask([this]{beginExecutionIfNeeded();}).get();return;
    }
    if(m_shutdownComplete)throw std::runtime_error("SimulationSession is terminal after shutdown");
    std::lock_guard<std::mutex> identityLock(m_executionIdentityMutex);
    // Chamado pelo lifecycle de controle antes de Scheduler::start(). O próprio mutex do
    // Scheduler serializa esta transição; não introduzimos uma segunda disciplina de lock.
    if (m_runtimeState.executionActive) return;
    std::random_device rd;
    uint64_t id = (static_cast<uint64_t>(rd()) << 32) ^ static_cast<uint64_t>(rd());
    if (id == 0) id = 1;
    m_runtimeState.sessionExecutionId = id;
    m_runtimeState.executionActive = true;
    m_signalRecorder.beginExecution(id,m_scheduler.nowNs());
    for (uint32_t index : m_activeComponentIndices) {
        if (auto* clock = dynamic_cast<components::Clock*>(m_componentInstances[index].get()))
            clock->onExecutionStart();
        if (auto* analyzer = dynamic_cast<components::LogicAnalyzer*>(m_componentInstances[index].get()))
            analyzer->beginHistory();
        if (auto* scope = dynamic_cast<components::Oscope*>(m_componentInstances[index].get()))
            scope->beginHistory();
        if (auto* audio = dynamic_cast<components::AudioOut*>(m_componentInstances[index].get()))
            audio->beginHistory();
    }
    for (const uint32_t index : m_plcComponentIndices) {
        if (index < m_componentInstances.size() && m_componentInstances[index])
            static_cast<plc::PlcComponent*>(m_componentInstances[index].get())->setSessionExecutionId(id);
    }
}

void SimulationSession::abortExecutionIfCurrent(uint64_t attemptedId) {
    if(m_scheduler.hasOwnerWorker() && !m_scheduler.isCurrentThreadWorker()){
        m_scheduler.submitOwnerTask([this,attemptedId]{abortExecutionIfCurrent(attemptedId);}).get();return;
    }
    std::lock_guard<std::mutex> identityLock(m_executionIdentityMutex);
    if (m_runtimeState.executionActive && m_runtimeState.sessionExecutionId == attemptedId)
        m_runtimeState.executionActive = false;
}

void SimulationSession::sendComponentEvent(uint32_t componentIndex, const ComponentEvent& event) {
    // Bug real de concorrência corrigido 2026-07-19: chamava `instance->onEvent()` sem sincronização
    // nenhuma -- pior que as races de container achadas na mesma auditoria, porque é uma mutação
    // concorrente do MESMO objeto que a thread do Scheduler chama stamp()/onEvent() dentro de
    // settleStep(). Fase 1 usou `trySynchronized` (estopgap, introduzia "ocupado" como falha nova);
    // fase 2 (aqui) move pra fila de comandos -- volta a ser sempre bem-sucedido do ponto de vista de
    // quem chama, igual ao contrato de antes do bug, só que agora sem race nenhuma.
    runViaCommandQueue([componentIndex, event](SimulationSession& self) {
        self.sendComponentEventUnlocked(componentIndex, event);
    });
}

void SimulationSession::sendComponentEventUnlocked(uint32_t componentIndex, const ComponentEvent& event) {
    // `m_scheduler.dirtySet()` (não `markDirty()`) porque `markDirty()` toma `m_mutex` de novo por
    // dentro -- quando isto roda via drainCommandQueue() dentro de settleUntilStableLocked(), o mutex
    // já está travado por quem chamou (mesmo cuidado documentado em `setPropertyUnlocked`, "mutex já
    // pertence ao wrapper"). Quando roda direto (worker não existe, ver `enqueueCommand`), não há
    // mutex nenhum pra disputar -- acesso direto também é seguro nesse caso.
    IComponentModel* instance = m_componentInstances.at(componentIndex).get();
    if (!instance) throw std::runtime_error("sendComponentEvent: componente removido");
    instance->onEvent(event);
    m_scheduler.dirtySet().insert(componentIndex);
}

void SimulationSession::rebuildTopologyIfNeeded() {
    if (!m_topologyDirty) return;

    std::vector<uint32_t> extraVarCountByComponent(m_componentInstances.size());
    std::vector<uint8_t> independentPinsByComponent(m_componentInstances.size(), 0);
    std::vector<uint8_t> referenceByComponent(m_componentInstances.size(), 0);
    for (uint32_t i : m_activeComponentIndices) {
        extraVarCountByComponent[i] = m_componentInstances[i]->extraVariableCount();
        independentPinsByComponent[i] = independentPinsAllowed() && m_componentInstances[i]->pinsElectricallyIndependent() ? 1 : 0;
        referenceByComponent[i] = groundReferenceAllowed() && m_componentInstances[i]->isGroundReference() ? 1 : 0;
        const std::span<Pin> pins = m_componentInstances[i]->pins();
        for (size_t local = 0; local < pins.size(); ++local) {
            m_componentInstances[i]->onPinConnectionChanged(
                local, m_netlist.isPinExternallyConnected(static_cast<uint32_t>(i), pins[local].id));
        }
    }

    const bool allowReuse = m_topologyReuseSafe;
    m_topologyReuseSafe = false;
    simulation::Topology previous = std::move(m_topology);
    std::vector<double> previousNodeVoltages = std::move(m_nodeVoltages);
    m_topology = m_netlist.rebuildTopology(extraVarCountByComponent, independentPinsByComponent, referenceByComponent);
    // Grupos novos não têm o stamp anterior de ninguém: o próximo commit de cada pino independente escreve tudo.
    m_independentPinStamps.resize(m_componentInstances.size());
    for (simulation::IndependentPinStamps& stamps : m_independentPinStamps) stamps.valid = false;
    m_nodeVoltages.assign(m_topology.listenersByNode.size(), 0.0);
    m_lastEdgeTimeNs.assign(m_topology.listenersByNode.size(), 0);
    m_topologyDirty = false;
    // Fase 3 do redesign de concorrência: `slotToNode`/`pinSlotsByComponent` do snapshot publicado
    // (ver publishSnapshot()) ficaram obsoletos -- a próxima publicação precisa recopiar os dois em
    // vez de reaproveitar o shared_ptr da publicação anterior.
    m_snapshotTopologyStale = true;

    // Preenche m_nodeVoltages ANTES do reset acima ter zerado tudo: grupo reaproveitado não passa
    // por MnaSolver::solve() de novo (`dirty()` continua false, ver CircuitGroup.hpp) -- sem isto,
    // a tensão de uma rede intocada cairia pra 0 no primeiro rebuild depois de qualquer edição em
    // OUTRA rede, porque o array inteiro acabou de ser zerado e ninguém reescreveria essas posições.
    if (allowReuse) {
        reuseUnaffectedCircuitGroups(previous, previousNodeVoltages);
    } else {
        // Deleção/split/túnel/pinos/componente: rebuild integral + restamp integral é o oracle.
        for (uint32_t i : m_activeComponentIndices) m_scheduler.dirtySet().insert(i);
    }
    m_previousNodeVoltages = m_nodeVoltages;
    m_mcuObserversDirty = true;
    m_mcuCouplingDirty = true;
}

void SimulationSession::computeMcuCouplingUnlocked() {
    m_mcuCouplingDirty = false;
    m_mcuCouplingByComponent.assign(m_componentInstances.size(), 0);
    for (uint32_t i : m_activeComponentIndices)
        if (m_componentInstances[i] && std::strcmp(m_componentInstances[i]->typeId(), "connectors.signal_tunnel") == 0) return;
    // Os ids: os nós, e depois um por componente (um bloco sem pinos entra pelos fios de sinal).
    const size_t nodeCount = m_topology.pinRefsByNode.size(), components = m_componentInstances.size();
    simulation::UnionFind ids(nodeCount + components);
    std::vector<char> reference(nodeCount, 0);
    for (size_t node = 0; node < nodeCount; ++node)
        for (const simulation::NodePinRef& ref : m_topology.pinRefsByNode[node])
            if (ref.componentIndex < components && m_componentInstances[ref.componentIndex] &&
                std::strcmp(m_componentInstances[ref.componentIndex]->typeId(), "other.ground") == 0)
                reference[node] = 1;
    for (size_t node = 0; node < nodeCount; ++node) {
        if (reference[node]) continue;
        for (const simulation::NodePinRef& ref : m_topology.pinRefsByNode[node])
            if (ref.componentIndex < components)
                ids.unite(static_cast<uint32_t>(nodeCount + ref.componentIndex), static_cast<uint32_t>(node));
    }
    for (const SignalWireDefinition& wire : m_signalWires)
        if (wire.sourceComponent < components && wire.targetComponent < components)
            ids.unite(static_cast<uint32_t>(nodeCount + wire.sourceComponent), static_cast<uint32_t>(nodeCount + wire.targetComponent));
    for (uint32_t i : m_mcuComponentIndices)
        if (i < components) m_mcuCouplingByComponent[i] = ids.find(static_cast<uint32_t>(nodeCount + i));
}

void SimulationSession::reuseUnaffectedCircuitGroups(simulation::Topology& previous,
                                                       const std::vector<double>& previousNodeVoltages) {
    // Agrupa componentIndex vivos por groupIndex, de um lado (`previous` ou `m_topology`) por vez.
    // `pinSlotsOf` nunca muda de número pra um componente já registrado (slot é append-only, nunca
    // reciclado -- .spec seção 7.2) -- por isso o MESMO slot de um componente vivo é um índice válido
    // tanto em `previous.resolutionBySlot` quanto em `m_topology.resolutionBySlot`, desde que o
    // componente já existisse na topologia anterior (checado abaixo por bounds).
    // Todos os pinos, não um só: um componente de pinos independentes (pinsElectricallyIndependent) está em vários grupos.
    const auto groupComponentSignatures = [this](const simulation::Topology& topology) {
        std::map<uint32_t, std::vector<uint32_t>> byGroup;
        for (uint32_t componentIndex : m_activeComponentIndices) {
            const auto& slots = m_netlist.pinSlotsOf(componentIndex);
            if (slots.empty()) continue;
            for (const auto& [pinId, slot] : slots) {
                (void)pinId;
                if (slot >= topology.resolutionBySlot.size()) continue; // registrado depois desta topologia
                if (topology.resolutionBySlot[slot].groupIndex == simulation::kNoGroup) continue; // o terra
                std::vector<uint32_t>& members = byGroup[topology.resolutionBySlot[slot].groupIndex];
                if (members.empty() || members.back() != componentIndex) members.push_back(componentIndex);
            }
        }
        std::map<std::vector<uint32_t>, uint32_t> bySignature;
        for (auto& [groupIndex, members] : byGroup) {
            std::sort(members.begin(), members.end());
            members.erase(std::unique(members.begin(), members.end()), members.end());
            bySignature.emplace(std::move(members), groupIndex);
        }
        return bySignature;
    };

    const std::map<std::vector<uint32_t>, uint32_t> oldBySignature = groupComponentSignatures(previous);
    const std::map<std::vector<uint32_t>, uint32_t> newBySignature = groupComponentSignatures(m_topology);

    std::vector<bool> groupReused(m_topology.groups.size(), false);
    for (const auto& [members, newGroupIndex] : newBySignature) {
        const auto oldIt = oldBySignature.find(members);
        if (oldIt == oldBySignature.end()) continue; // conjunto de componentes mudou -- rede nova/afetada
        const uint32_t oldGroupIndex = oldIt->second;

        // Estado iterativo de componente não linear nunca atravessa uma revisão topológica, mesmo
        // quando a ilha parece estruturalmente idêntica. Ele deve reestabilizar contra o novo oracle.
        if (std::any_of(members.begin(), members.end(), [this](uint32_t componentIndex) {
                return m_componentInstances[componentIndex]->isNonlinear();
            })) continue;

        // Mesmo conjunto de componentes não basta: a MESMA fiação entre eles pode ainda assim ter
        // mudado (ex: A-B e B-C viram A-B, B-C E A-C -- 4 nós encolhem pra 3 sem o conjunto de
        // componentes mudar). Só reaproveita se TODO pino de TODO membro caiu no MESMO índice local
        // (linha/coluna da matriz) nos dois lados -- aí sim a estampa acumulada continua válida.
        bool sameStructure = true;
        for (uint32_t componentIndex : members) {
            for (const auto& [pinId, slot] : m_netlist.pinSlotsOf(componentIndex)) {
                (void)pinId;
                // Um pino independente noutro grupo não é desta rede.
                if (m_topology.resolutionBySlot[slot].groupIndex != newGroupIndex) continue;
                if (previous.resolutionBySlot[slot].groupIndex != oldGroupIndex ||
                    previous.resolutionBySlot[slot].localIndex != m_topology.resolutionBySlot[slot].localIndex) {
                    sameStructure = false;
                    break;
                }
            }
            if (!sameStructure) break;
            const uint32_t extraCount = m_componentInstances[componentIndex]->extraVariableCount();
            if (extraCount > 0 &&
                previous.extraVariablesByComponent[componentIndex].baseLocalIndex !=
                    m_topology.extraVariablesByComponent[componentIndex].baseLocalIndex) {
                sameStructure = false;
            }
            if (!sameStructure) break;
        }
        if (!sameStructure) continue;
        if (previous.groups[oldGroupIndex].totalSize() != m_topology.groups[newGroupIndex].totalSize()) continue; // defensivo, não deveria divergir se sameStructure
        // Compactar union-find pode deslocar IDs GLOBAIS de redes posteriores quando uma adição
        // funde duas redes anteriores na ordem de slots. CircuitGroup carrega esses IDs; sem igualdade
        // exata, mover a matriz escreveria tensões nos nós errados mesmo com índices locais iguais.
        if (previous.groups[oldGroupIndex].nodeIndices() != m_topology.groups[newGroupIndex].nodeIndices()) continue;

        m_topology.groups[newGroupIndex] = std::move(previous.groups[oldGroupIndex]);
        groupReused[newGroupIndex] = true;

        // O grupo reaproveitado não vai passar por solve() de novo (não está dirty) -- sem isto a
        // leitura de tensão desses nós ficaria em 0.0 (valor do assign() em rebuildTopologyIfNeeded)
        // até a rede voltar a ficar dirty por algum outro motivo. Índices são os mesmos dos dois
        // lados por construção (sameStructure já garantiu que nada mudou nessa rede).
        for (uint32_t nodeIndex : m_topology.groups[newGroupIndex].nodeIndices()) {
            if (nodeIndex < previousNodeVoltages.size()) m_nodeVoltages[nodeIndex] = previousNodeVoltages[nodeIndex];
        }
    }

    // Só marca dirty quem está num grupo NÃO reaproveitado -- grupo reaproveitado já tem a estampa
    // certa (nada mudou na rede dele), re-stampar seria trabalho jogado fora sem efeito no resultado.
    for (uint32_t componentIndex : m_activeComponentIndices) {
        const auto& slots = m_netlist.pinSlotsOf(componentIndex);
        const bool inNewGroup = std::any_of(slots.begin(), slots.end(), [&](const auto& pin) {
            const uint32_t groupIndex = m_topology.resolutionBySlot[pin.second].groupIndex;
            return groupIndex != simulation::kNoGroup && !groupReused[groupIndex];
        });
        if (inNewGroup) m_scheduler.dirtySet().insert(componentIndex);
    }
}

bool SimulationSession::settleStep() {
    const bool profile = m_performanceProfilingEnabled.load(std::memory_order_relaxed);
    // TEMPORARY (ConsumerTrace investigation, round 5) -- no-op unless
    // LASECSIMUL_MCU_CONSUMER_TRACE=1; attributes settleStep()'s CPU cost by phase, following the
    // existing wall-clock profiling blocks already here (m_topologyNanoseconds/
    // m_deviceStampNanoseconds/m_solverNanoseconds) but using per-thread CPU cycles (same
    // QueryThreadCycleTime()-based mechanism validated in round 4) instead of wall time, plus a
    // per-component stamp breakdown. Every phase boundary below is one that already existed in
    // this function; nothing about ITS behavior is changed, only wrapped with timing. See
    // ConsumerTrace.hpp.
    const bool tracing = mcu::diag::traceEnabled();
    const uint64_t settleStepSeq = tracing ? mcu::diag::nextSettleStepSequence() : 0;
    const uint64_t phaseStartCpuNs = tracing ? mcu::diag::currentThreadCpuTimeNs() : 0;
    uint64_t topologyCpuNs = 0, stampingCpuNs = 0, mnaSolveCpuNs = 0, propagationCpuNs = 0, convergenceCpuNs = 0;

    const bool topologyWasDirty = m_topologyDirty;
    const auto topologyStart = profile && topologyWasDirty ? std::chrono::steady_clock::now()
                                                            : std::chrono::steady_clock::time_point{};
    const uint64_t topologyCpu0 = tracing ? mcu::diag::currentThreadCpuTimeNs() : 0;
    rebuildTopologyIfNeeded();
    rebuildSignalRoutesIfNeeded();
    refreshMcuObserversIfNeeded();
    if (tracing) topologyCpuNs = mcu::diag::currentThreadCpuTimeNs() - topologyCpu0;
    if (profile && topologyWasDirty) {
        m_topologyRebuilds.fetch_add(1, std::memory_order_relaxed);
        m_topologyNanoseconds.fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - topologyStart).count()), std::memory_order_relaxed);
    }

    // O circuito vai mudar neste instante: os bytes que um SPI mandou sem bordas antes dele chegam primeiro.
    for (uint32_t i : m_mcuComponentIndices)
        static_cast<mcu::McuComponent*>(m_componentInstances[i].get())
            ->advanceWires(m_scheduler.nowNsUnlocked(), mcu::WireMoment::Settle);

    if (m_scheduler.dirtySet().empty()) return false; // circuito estável, nada a fazer

    // 1. Estampa todo componente dirty — cada um só vê o CircuitGroup a que pertence (passada 2
    //    do Netlist garante que todos os pinos de um componente caem no mesmo grupo).
    const auto& dirtyComponents = m_scheduler.dirtySet().dense();
    m_stampedThisRound.assign(dirtyComponents.begin(), dirtyComponents.end());
    m_stampedNonlinearThisRound.clear();
    const auto deviceStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    const uint64_t stampingCpu0 = tracing ? mcu::diag::currentThreadCpuTimeNs() : 0;
    for (uint32_t componentIndex : m_stampedThisRound) {
        IComponentModel* component = m_componentInstances[componentIndex].get();
        if (std::binary_search(m_nonlinearComponentIndices.begin(), m_nonlinearComponentIndices.end(),
                               componentIndex)) {
            m_stampedNonlinearThisRound.push_back(componentIndex);
        }
        simulation::ComponentStampResolution& stampResolution = m_topology.stampResolutionByComponent[componentIndex];
        const uint32_t groupIndex = stampResolution.groupIndex;
        if (groupIndex == UINT32_MAX) continue; // componente sem pinos (não deveria existir)

        std::optional<uint32_t> extraVarBase;
        if (component->extraVariableCount() > 0) {
            extraVarBase = m_topology.extraVariablesByComponent[componentIndex].baseLocalIndex;
        }

        const std::span<const Pin> componentPins = component->pins();
        std::vector<uint32_t>& byOrdinal = stampResolution.localIndexByPinOrdinal;
        if (byOrdinal.size() != componentPins.size()) {
            byOrdinal.assign(componentPins.size(), UINT32_MAX);
            for (size_t ordinal = 0; ordinal < componentPins.size(); ++ordinal) {
                const auto it = stampResolution.localIndexByPinId.find(componentPins[ordinal].id);
                if (it != stampResolution.localIndexByPinId.end()) byOrdinal[ordinal] = it->second;
            }
        }
        // Pinos independentes (um MCU, o analisador lógico): cada pino no grupo da sua rede, e só o que mudou é escrito.
        std::optional<simulation::ComponentMatrixView> groupView;
        std::optional<simulation::IndependentPinsMatrixView> pinsView;
        if (stampResolution.independentPins()) {
            std::vector<uint32_t>& groupByOrdinal = stampResolution.groupIndexByPinOrdinal;
            if (groupByOrdinal.size() != componentPins.size()) {
                groupByOrdinal.assign(componentPins.size(), UINT32_MAX);
                for (size_t ordinal = 0; ordinal < componentPins.size(); ++ordinal) {
                    const auto it = stampResolution.groupIndexByPinId.find(componentPins[ordinal].id);
                    if (it != stampResolution.groupIndexByPinId.end()) groupByOrdinal[ordinal] = it->second;
                }
            }
            if (m_independentPinStamps.size() <= componentIndex) m_independentPinStamps.resize(componentIndex + 1);
            pinsView.emplace(m_topology.groups, stampResolution, componentIndex, componentPins,
                             &m_independentPinStamps[componentIndex]);
        } else {
            groupView.emplace(m_topology.groups[groupIndex], stampResolution.localIndexByPinId, componentIndex,
                              extraVarBase, componentPins, byOrdinal);
        }
        MnaMatrixView& view = pinsView ? static_cast<MnaMatrixView&>(*pinsView) : static_cast<MnaMatrixView&>(*groupView);
        const uint64_t oneStampCpu0 = tracing ? mcu::diag::currentThreadCpuTimeNs() : 0;
        try {
            component->stamp(view);
            // LeakageGuard (D9, docs/25-auditoria-arquitetural-core-2026-07-09.md): aplicado pelo
            // framework, SEMPRE depois de stamp() (nunca antes -- teria que assumir o pino "vazio"
            // antes mesmo de stamp() decidir se ia estampar de verdade ali ou não; aplicar depois é
            // seguro porque a condutância de fuga é somada, não substitui nada que já foi estampado).
            const std::span<Pin> pins = component->pins();
            for (uint32_t localIndex : component->leakagePinIndices()) {
                if (localIndex < pins.size()) view.addConductanceToGround(pins[localIndex], kLeakageGuardConductance);
            }
            if (pinsView) pinsView->commit();
            else groupView->commit();
        } catch (const std::exception& e) {
            // Fronteira de robustez (não é o CrashGuard de plugin — isso é defesa geral contra
            // exceção de qualquer stamp(), built-in ou plugin, escapando e derrubando a thread do
            // Scheduler). Ver .spec, seção 7.2.
            // Um stamp() que lança costuma lançar em todo passo: porteiro (ver RateLimitedLog).
            uint64_t suppressed = 0;
            if (m_stampFailureLog.shouldEmit(suppressed)) {
                std::fprintf(stderr, "[SimulationSession] stamp() de componente %u lançou: %s "
                                     "(%llu ocorrência(s) omitida(s) nos últimos %.0f s)\n",
                             componentIndex, e.what(), static_cast<unsigned long long>(suppressed),
                             m_stampFailureLog.intervalSeconds());
            }
        }
        if (tracing) {
            mcu::diag::traceComponentStamp(settleStepSeq, componentIndex,
                                            mcu::diag::currentThreadCpuTimeNs() - oneStampCpu0);
        }
    }
    if (tracing) stampingCpuNs = mcu::diag::currentThreadCpuTimeNs() - stampingCpu0;
    if (profile) {
        m_componentStamps.fetch_add(m_stampedThisRound.size(), std::memory_order_relaxed);
        m_deviceStampNanoseconds.fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - deviceStart).count()), std::memory_order_relaxed);
    }
    m_scheduler.dirtySet().clear();

    // 2. Resolve só os grupos dirty (admitância ou corrente mudou) — em paralelo entre si.
    const auto solverStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    const uint64_t solveCpu0 = tracing ? mcu::diag::currentThreadCpuTimeNs() : 0;
    m_mnaSolver.solve(m_topology.groups, m_nodeVoltages, settleStepSeq);
    ++m_solutionGeneration;
    if (tracing) mnaSolveCpuNs = mcu::diag::currentThreadCpuTimeNs() - solveCpu0;
    if (profile) {
        m_solverCalls.fetch_add(1, std::memory_order_relaxed);
        m_solverNanoseconds.fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - solverStart).count()), std::memory_order_relaxed);
    }

    // 2b. Instrumentos que leem a solução (amperímetro, voltímetro): a leitura acompanha TODA
    //     solução, não só quando o próprio componente é reestampado (ver observesSolution()).
    for (uint32_t componentIndex : bridgeCacheUnlocked().solutionObserverIndices) {
        if (componentIndex >= m_topology.stampResolutionByComponent.size()) continue;
        IComponentModel* component = m_componentInstances[componentIndex].get();
        const simulation::ComponentStampResolution& resolution = m_topology.stampResolutionByComponent[componentIndex];
        if (!component || resolution.groupIndex == UINT32_MAX) continue;
        if (resolution.independentPins()) {
            // Montados no stamp, que todo componente recebe depois de uma topologia nova.
            const std::span<const Pin> componentPins = component->pins();
            if (resolution.localIndexByPinOrdinal.size() != componentPins.size() ||
                resolution.groupIndexByPinOrdinal.size() != componentPins.size()) continue;
            const simulation::IndependentPinsMatrixView view(m_topology.groups, resolution, componentIndex, componentPins, nullptr);
            if (component->observeSolution(view)) m_scheduler.dirtySet().insert(componentIndex);
            continue;
        }
        const simulation::ComponentMatrixView view(m_topology.groups[resolution.groupIndex], resolution.localIndexByPinId);
        if (component->observeSolution(view)) m_scheduler.dirtySet().insert(componentIndex);
    }

    // 3. Nó cuja tensão de fato mudou: marca dirty quem tem pino lá (listenersByNode).
    const uint64_t propagationCpu0 = tracing ? mcu::diag::currentThreadCpuTimeNs() : 0;
    if (m_mcuPinVoltages.size() != m_mcuComponentIndices.size()) m_mcuPinVoltages.assign(m_mcuComponentIndices.size(), {});
    for (size_t node = 0; node < m_nodeVoltages.size(); ++node) {
        if (std::abs(m_nodeVoltages[node] - m_previousNodeVoltages[node]) > kVoltageEpsilon) {
            for (uint32_t listener : m_topology.listenersByNode[node]) {
                const auto mcu = std::lower_bound(m_mcuComponentIndices.begin(), m_mcuComponentIndices.end(), listener);
                if (mcu != m_mcuComponentIndices.end() && *mcu == listener) {
                    // Um MCU só lê a tensão: ela vai direto aos módulos dele (passo 3c), sem reestampar.
                    for (const simulation::NodePinRef& ref : m_topology.pinRefsByNode[node])
                        if (ref.componentIndex == listener)
                            m_mcuPinVoltages[static_cast<size_t>(mcu - m_mcuComponentIndices.begin())].push_back(
                                {ref.localPinIndex, m_nodeVoltages[node]});
                    continue;
                }
                m_scheduler.dirtySet().insert(listener);
                lasecsimul::simulation::diag::ProvenanceTracker::instance().recordDirty(
                    lasecsimul::simulation::diag::DirtyOrigin::VoltageListener, listener,
                    m_scheduler.nowNsUnlocked(), static_cast<uint32_t>(node),
                    m_previousNodeVoltages[node], m_nodeVoltages[node]);
            }
        }
    }

    // 3b. Borda digital (cruzou kDigitalLevelThreshold): dispara ComponentEvent{kPinChangeEventTag}
    // pra CADA pino presente naquele nó (built-in ou plugin, sem dedup -- pinRefsByNode, não
    // listenersByNode). É a ÚNICA fonte de PIN_CHANGE do Core hoje -- protocolo (I2C/SPI/1-wire,
    // ex: WS2812) é decodificado pelo PRÓPRIO device a partir de bordas reais de pino, igual ao
    // SimulIDE -- não por um "barramento" que pula a simulação elétrica.
    for (size_t node = 0; node < m_nodeVoltages.size(); ++node) {
        const bool wasHigh = m_previousNodeVoltages[node] > kDigitalLevelThreshold;
        const bool isHigh = m_nodeVoltages[node] > kDigitalLevelThreshold;
        if (wasHigh == isHigh) continue;

        const uint64_t nowNs = m_scheduler.nowNsUnlocked();
        const uint64_t elapsedNs = nowNs - m_lastEdgeTimeNs[node];
        m_lastEdgeTimeNs[node] = nowNs;
        const uint32_t elapsedClamped =
            static_cast<uint32_t>(std::min<uint64_t>(elapsedNs, std::numeric_limits<uint32_t>::max()));

        for (const simulation::NodePinRef& ref : m_topology.pinRefsByNode[node]) {
            IComponentModel* listener = m_componentInstances[ref.componentIndex].get();
            if (!listener) continue;
            listener->onEvent(ComponentEvent{kPinChangeEventTag, ref.localPinIndex, isHigh ? 1u : 0u, elapsedClamped});
        }
    }

    // 3c. A tensão nova dos pinos de cada MCU, depois das bordas: só volta a estampar o MCU cujas saídas
    //     dependem dela (a falha de um PWM, por exemplo).
    for (size_t i = 0; i < m_mcuComponentIndices.size(); ++i) {
        std::vector<mcu::McuPinVoltage>& voltages = m_mcuPinVoltages[i];
        if (voltages.empty()) continue;
        const uint32_t mcuIndex = m_mcuComponentIndices[i];
        if (static_cast<mcu::McuComponent*>(m_componentInstances[mcuIndex].get())->applyNodeVoltages(voltages))
            m_scheduler.dirtySet().insert(mcuIndex);
        voltages.clear();
    }

    m_previousNodeVoltages = m_nodeVoltages;
    if (tracing) propagationCpuNs = mcu::diag::currentThreadCpuTimeNs() - propagationCpu0;

    // 4. Componente não-linear que estampou neste round e ainda não convergiu pede outra
    //    iteração — mesmo que nenhum vizinho tenha mudado tensão o bastante pra disparar isso via
    //    listener (passo 3). Sem componente não-linear real hoje, isto nunca dispara de fato; é
    //    só o contrato/mecânica fixados (ver .spec, seção 7.4) — Newton-Raphson de verdade
    //    (critério de convergência, diodo/transistor) fica para depois.
    const uint64_t convergenceCpu0 = tracing ? mcu::diag::currentThreadCpuTimeNs() : 0;
    bool anyNonlinearPending = false;
    if (m_nonlinearIterations < kMaxNonlinearIterations) {
        for (uint32_t componentIndex : m_stampedNonlinearThisRound) {
            IComponentModel* component = m_componentInstances[componentIndex].get();
            if (!component->hasConverged()) {
                m_scheduler.dirtySet().insert(componentIndex);
                anyNonlinearPending = true;
            }
        }
    } else {
        // Um circuito que não converge num passo tende a não convergir nos seguintes (amp-ops
        // disputando a região): porteiro, senão uma linha por passo afoga o host (ver RateLimitedLog).
        uint64_t suppressed = 0;
        if (m_nonConvergenceLog.shouldEmit(suppressed)) {
            std::fprintf(stderr, "[SimulationSession] %u componente(s) não convergiram após %u iterações — "
                                  "seguindo com último ponto de operação (%llu ocorrência(s) omitida(s) nos últimos %.0f s)\n",
                         static_cast<unsigned>(m_stampedNonlinearThisRound.size()), kMaxNonlinearIterations,
                         static_cast<unsigned long long>(suppressed), m_nonConvergenceLog.intervalSeconds());
        }
    }
    m_nonlinearIterations = anyNonlinearPending ? m_nonlinearIterations + 1 : 0;
    if (tracing) convergenceCpuNs = mcu::diag::currentThreadCpuTimeNs() - convergenceCpu0;

    if (tracing) {
        const uint64_t totalCpuNs = mcu::diag::currentThreadCpuTimeNs() - phaseStartCpuNs;
        const uint64_t accountedCpuNs = topologyCpuNs + stampingCpuNs + mnaSolveCpuNs + propagationCpuNs + convergenceCpuNs;
        mcu::diag::traceSettleStepPhase(mcu::diag::SettleStepPhaseEntry{
            /*hostTsNs=*/0, settleStepSeq, totalCpuNs, topologyCpuNs, stampingCpuNs,
            static_cast<uint64_t>(m_stampedThisRound.size()), mnaSolveCpuNs, propagationCpuNs, convergenceCpuNs,
            totalCpuNs > accountedCpuNs ? totalCpuNs - accountedCpuNs : 0});
    }

    // Ainda há trabalho se algum componente ficou dirty (uma tensão que mudou já marcou quem a usa, no
    // passo 3) ou se algum não-linear pediu outra iteração — isso é o "settle loop" da seção 7 do .spec:
    // só avança Δt quando esta função devolve false.
    const bool moreWork = anyNonlinearPending || !m_scheduler.dirtySet().empty();
    // Assentou: a fila LEGACY de um MCU que esperava sua última mudança assentar pode seguir.
    if (!moreWork) {
        for (uint32_t i : m_mcuComponentIndices)
            static_cast<mcu::McuComponent*>(m_componentInstances[i].get())->onSettleFinished();
    }
    return moreWork;
}

} // namespace lasecsimul::session
