#include "FpgaComponent.hpp"

#include <algorithm>
#include <chrono>
#include <stdexcept>
#include <thread>

namespace lasecsimul::fpga {

namespace {

std::vector<uint32_t> collectInputLocalIndices(const std::vector<FpgaPinBit>& pinBits) {
    std::vector<uint32_t> indices;
    for (uint32_t i = 0; i < pinBits.size(); ++i) {
        if (pinBits[i].isInput) indices.push_back(i);
    }
    return indices;
}

} // namespace

FpgaComponent::FpgaComponent(simulation::Scheduler& scheduler, std::unique_ptr<RtlBackend> backend,
                             FpgaComponentConfig config)
    : m_scheduler(scheduler), m_controller(std::move(backend)), m_pinBits(mapPorts(config.ports)),
      m_vcc(config.vcc), m_advanceTimeout(config.advanceTimeout) {
    m_compileRequest.sources = config.sources;
    m_compileRequest.topEntity = config.topEntity;
    m_compileRequest.standard = config.standard;
    m_compileRequest.inputBitCount = countInputBits(config.ports);
    m_compileRequest.outputBitCount = countOutputBits(config.ports);
    m_pins.reserve(m_pinBits.size());
    for (const FpgaPinBit& bit : m_pinBits) m_pins.push_back(Pin{bit.pinId});
    m_inputLocalIndices = collectInputLocalIndices(m_pinBits);
    // 'X' pra saída ainda não reportada pelo GHDL (fica flutuando via toVoltageStamp até a
    // primeira resposta real); 'Zero' pra entrada ainda não amostrada (stamp() sobrescreve antes
    // de qualquer advanceLockstep real usar o valor -- ver comentário de onAssignedIndex/start()).
    m_currentValue.assign(m_pinBits.size(), LogicValue::X);
    m_lastSentToGhdl.assign(m_pinBits.size(), LogicValue::X);
    m_inputChangesScratch.reserve(m_inputLocalIndices.size());
    for (uint32_t i = 0; i < m_pinBits.size(); ++i) {
        const FpgaPinBit& bit = m_pinBits[i];
        if (!bit.isInput) m_outputLocalIndex.emplace((static_cast<uint64_t>(bit.portIndex) << 32) | bit.bitIndex, i);
    }
}

FpgaComponent::~FpgaComponent() {
    if (m_controller.isRunning()) m_controller.stop();
}

void FpgaComponent::stamp(MnaMatrixView& matrix) {
    for (size_t i = 0; i < m_pins.size(); ++i) {
        if (m_pinBits[i].isInput) {
            const double voltage = matrix.getNodeVoltage(m_pins[i]);
            m_currentValue[i] = fromVoltage(voltage);
        } else {
            const DriveStamp stamp = toVoltageStamp(m_currentValue[i], m_vcc);
            matrix.addConductanceToGround(m_pins[i], stamp.conductance);
            matrix.addCurrentToGround(m_pins[i], stamp.currentSource);
        }
    }
}

void FpgaComponent::start() {
    m_advancePending = false;
    const RtlCompileResult compileResult = m_controller.compile(m_compileRequest);
    if (!compileResult.ok) {
        m_health = PluginHealthStatus::Faulted;
        throw std::runtime_error("FpgaComponent: falha ao compilar VHDL -- " + compileResult.log);
    }
    m_controller.start();
    m_health = PluginHealthStatus::Ok;
    m_forceFullInputResend = true; // plano: "Initial-input correctness" -- amostra tudo incondicionalmente
    if (m_componentIndex != kNoIndex) m_scheduler.markDirty(m_componentIndex); // garante stamp() fresco antes do 1o advance
}

void FpgaComponent::stop() { m_advancePending = false; m_stagedReady = false; m_stagedOutputChanges.clear(); m_controller.stop(); }

void FpgaComponent::restart() {
    stop();
    start();
}

void FpgaComponent::setSources(std::vector<std::string> sources, std::string topEntity, std::string standard) {
    m_compileRequest.sources = std::move(sources);
    m_compileRequest.topEntity = std::move(topEntity);
    m_compileRequest.standard = std::move(standard);
}

bool FpgaComponent::applyOutputChanges(std::span<const GhdlChangeEntry> changes) {
    bool changedAny = false;
    for (const GhdlChangeEntry& change : changes) {
        const uint64_t key = (static_cast<uint64_t>(change.portIndex) << 32) | change.bitIndex;
        const auto found = m_outputLocalIndex.find(key);
        if (found == m_outputLocalIndex.end()) continue;
        if (m_currentValue[found->second] == change.value) continue;
        m_currentValue[found->second] = change.value;
        changedAny = true;
    }
    return changedAny;
}

void FpgaComponent::transitionToFaulted() {
    m_advancePending = false;
    m_health = PluginHealthStatus::Faulted;
    try {
        m_controller.stop();
    } catch (...) {
        // O estado Faulted já é a fonte de verdade; cleanup é best-effort neste caminho de erro.
    }
}

void FpgaComponent::requestAcceptedStep(uint64_t /*previousNs*/, uint64_t nextNs) {
    m_stagedReady = false;
    m_stagedOutputChanges.clear();
    if (m_health == PluginHealthStatus::Faulted) return;
    if (!m_controller.isRunning()) return; // nunca iniciado, ou já parado deliberadamente -- não é falha

    if (m_advancePending) {
        transitionToFaulted();
        throw std::logic_error("FPGA accepted-step request overlaps an unfinished request");
    }
    m_inputChangesScratch.clear();
    for (size_t i = 0; i < m_pins.size(); ++i) {
        if (!m_pinBits[i].isInput) continue;
        if (!m_forceFullInputResend && m_currentValue[i] == m_lastSentToGhdl[i]) continue;
        m_inputChangesScratch.push_back(GhdlChangeEntry{m_pinBits[i].portIndex, m_pinBits[i].bitIndex, m_currentValue[i]});
        m_lastSentToGhdl[i] = m_currentValue[i];
    }
    m_forceFullInputResend = false;

    try {
        m_controller.requestAdvanceTo(nextNs, m_inputChangesScratch);
    } catch (...) {
        transitionToFaulted();
        throw;
    }

    m_advanceDeadline = std::chrono::steady_clock::now() + m_advanceTimeout;
    m_advancePending = true;
}

void FpgaComponent::finishAcceptedStep() {
    if (!m_advancePending || m_health == PluginHealthStatus::Faulted) return;
    // Bloqueia a thread worker do Scheduler de propósito -- é o design lockstep (plano: "GHDL é
    // comandado, o Core continua sendo a autoridade do tempo"). Nunca sem limite: um GHDL
    // travado/morto (Caso E) não pode travar o Core inteiro pra sempre.
    GhdlAdvanceReply reply;
    for (;;) {
        reply = m_controller.pollReply();
        if (reply.ready) break;
        if (!m_controller.isRunning()) {
            transitionToFaulted();
            throw std::runtime_error("GHDL stopped before the accepted-step reply");
        }
        if (std::chrono::steady_clock::now() > m_advanceDeadline) {
            transitionToFaulted();
            throw std::runtime_error("GHDL accepted-step reply timed out");
        }
        m_controller.waitForReply();
    }

    m_advancePending = false;
    if (reply.overflow) {
        transitionToFaulted();
        throw std::runtime_error("GHDL accepted-step reply overflowed its output buffer");
    }

    m_stagedOutputChanges = std::move(reply.outputChanges);
    m_stagedReady = true;
}

void FpgaComponent::prepareAcceptedStepPublication() {
    if (!m_stagedReady || m_health == PluginHealthStatus::Faulted) return;
    const bool outputsChanged = std::any_of(m_stagedOutputChanges.begin(),m_stagedOutputChanges.end(),[this](const auto& change) {
        const uint64_t key=(static_cast<uint64_t>(change.portIndex)<<32)|change.bitIndex;
        const auto found=m_outputLocalIndex.find(key);
        if(found==m_outputLocalIndex.end())throw std::runtime_error("GHDL staged an unknown FPGA output");
        return m_currentValue[found->second]!=change.value;
    });
    // Reserve the only potentially allocating Core-side publication before any participant mutates.
    if (outputsChanged && m_componentIndex != kNoIndex) m_scheduler.dirtySet().insert(m_componentIndex);
}

void FpgaComponent::publishAcceptedStep() noexcept {
    if (!m_stagedReady || m_health == PluginHealthStatus::Faulted) return;
    try {
        (void)applyOutputChanges(m_stagedOutputChanges);
        m_stagedOutputChanges.clear();
        m_stagedReady = false;
    } catch (...) {
        // Publication is the no-throw tail of the global barrier. GHDL cannot
        // rewind its accepted time, so contain the backend in Faulted state.
        try { transitionToFaulted(); }
        catch (...) { m_health=PluginHealthStatus::Faulted;m_advancePending=false;m_stagedReady=false; }
        m_stagedOutputChanges.clear();
    }
    // Achado real: `advanceLockstep` roda de DENTRO de `TimeStepCommitFn`, um callback do
    // Scheduler já invocado com `m_mutex` retido pela MESMA thread -- `markDirty()`'s `try_lock`
    // falha nesse caso (mutex não-recursivo) e cai no caminho `m_pendingDirty`, que só é mesclado
    // de dentro do PRÓPRIO loop de settle do Scheduler (`mergePendingDirtyLocked`), nunca por uma
    // chamada solta e posterior a `SimulationSession::settleStep()`. `dirtySet()` é documentado
    // (Scheduler.hpp) como seguro de chamar "de dentro do callback de settle" -- exatamente esta
    // situação, mesmo padrão que `TimeStepBeginFn` já usa (`m_scheduler.dirtySet().insert(i)`)
    // pra componentes reativos.
}

void FpgaComponent::cancelAcceptedStep() noexcept {
    if (!m_advancePending && !m_stagedReady) return;
    try { transitionToFaulted(); }
    catch (...) { m_health = PluginHealthStatus::Faulted; m_advancePending = false; m_stagedReady = false; }
    m_stagedOutputChanges.clear();
}

void FpgaComponent::advanceLockstep(uint64_t previousNs, uint64_t nextNs) {
    requestAcceptedStep(previousNs, nextNs);
    finishAcceptedStep();
    prepareAcceptedStepPublication();
    publishAcceptedStep();
}

} // namespace lasecsimul::fpga
