#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#endif
#include "McuComponent.hpp"
#include "lqemu/CheckedPinChanges.hpp"
#include "ConsumerTrace.hpp"
#include "lasecsimul/CausalTrace.hpp"
#include "lasecsimul/mcu_abi.h"
#include "lasecsimul/qemu_arena_abi.h"
#include "mcu/qemu/VnextBArbiter.hpp"
#include "simulation/SettleProvenance.hpp"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <limits>
#include <span>
#include <thread>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#endif

namespace lasecsimul::mcu {

namespace {
uint64_t qemuEventTimeNs(uint64_t originNs, uint64_t virtualTimePs) {
    const uint64_t deltaNs = virtualTimePs / 1000u + (virtualTimePs % 1000u != 0 ? 1u : 0u);
    if (deltaNs > std::numeric_limits<uint64_t>::max() - originNs) return std::numeric_limits<uint64_t>::max();
    return originNs + deltaNs;
}

// PLAN_MTTCG_VNEXT_B_CAUSALITY.md section 10.5: VNEXT_B's lasec_at_event::timestamp_ns is
// already nanoseconds (QEMU_CLOCK_VIRTUAL at publish time, see softmmu/vnext_b.c), unlike the
// legacy arena's picosecond simuTimePs -- a dedicated, explicitly-named nanosecond helper
// instead of silently reusing qemuEventTimeNs()'s ps-to-ns division on an already-ns value.
uint64_t vnextEventTimeNs(uint64_t originNs, uint64_t timestampNs) {
    if (timestampNs > std::numeric_limits<uint64_t>::max() - originNs) return std::numeric_limits<uint64_t>::max();
    return originNs + timestampNs;
}

// TEMPORARY (ConsumerTrace investigation, see ConsumerTrace.hpp) -- raw snapshot of queue
// indices, same fields/no-lock convention the test's own diagnostic prints already use.
struct QueueSnap { uint64_t writeIndex = 0; uint64_t readIndex = 0; };
QueueSnap snapshotQueue(const qemu::QemuArenaBridge& arena) {
    const LsdnQemuArena* a = arena.arena();
    return a ? QueueSnap{a->queueWriteIndex, a->queueReadIndex} : QueueSnap{};
}

// TEMPORARY (ConsumerTrace investigation, round 8): raw, read-only peek at the newest
// (tail) queued entry's timestamp -- same no-side-effect convention as arena.poll()'s own peek at
// the head. 0 if the queue is empty. Used only for the backlog-horizon diagnostic.
uint64_t tailSimuTimePs(const qemu::QemuArenaBridge& arena, uint64_t writeIndex, uint64_t readIndex) {
    if (writeIndex <= readIndex) return 0;
    const LsdnQemuArena* a = arena.arena();
    if (!a) return 0;
    const uint64_t slot = (writeIndex - 1) % LSDN_QEMU_ARENA_QUEUE_DEPTH;
    return a->queue[slot].simuTime;
}

// Lockstep exato: maior intervalo de tempo do guest sem sincronizar com o Core, mesmo sem eventos.
// MantÃ©m o guest no ritmo do tempo real (o Core faz o pacing) e o tempo da sessÃ£o andando. Medido
// (2026-10-29): 5 ou 10 ms dividem as sincronizaÃ§Ãµes por 2 sem ganhar ritmo -- cada uma sÃ³ demora mais.
constexpr uint64_t kLockstepQuantumNs = 1'000'000;
// O mesmo teto para um QEMU da ABI 1.3: depois de uma escrita ele mesmo para em 1 ms, e o horizonte se renova
// enquanto ele anda -- com o guest quieto sao 200 sincronizacoes por segundo em vez de 1000.
constexpr uint64_t kLockstepQuietQuantumNs = LSDN_GUEST_MAX_LEAD_NS;
// Folga sobre a posiÃ§Ã£o provada dos outros MCUs em lockstep: sem ela os dois guests esperariam um pelo
// outro para sempre. Ã‰ o maior atraso com que um sinal entre dois MCUs pode chegar.
constexpr uint64_t kLockstepPeerLookaheadNs = 10'000;

// LASECSIMUL_LOCKSTEP_TRACE=1: onde vai o tempo de parede de cada sincronizaÃ§Ã£o do lockstep.
bool lockstepTraceEnabled() {
    static const bool enabled = [] {
        const char* value = std::getenv("LASECSIMUL_LOCKSTEP_TRACE");
        return value && *value && std::strcmp(value, "0") != 0;
    }();
    return enabled;
}
uint64_t steadyNowNs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

// SÃ³ o que stamp() aplica a um pino: uma fonte analÃ³gica (que prevalece), o nÃ­vel de um pino dirigido, ou o
// pull de um nÃ£o dirigido.
uint8_t electricalPinState(uint8_t state) {
    constexpr uint8_t kDriven = QemuModule::kPinOutputEnabled | QemuModule::kPinOutputHigh;
    constexpr uint8_t kPulls = QemuModule::kPinPullUp | QemuModule::kPinPullDown;
    if ((state & QemuModule::kPinAnalog) != 0) return QemuModule::kPinAnalog;
    return static_cast<uint8_t>(state & ((state & QemuModule::kPinOutputEnabled) != 0 ? kDriven : kPulls));
}

// LASEC_AT_KIND_WRITE_RUN: `count` escritas seguidas no mesmo registrador, base + i * step | data[i]. Uma
// escrita comum e' a rajada de uma.
struct WriteRun {
    uint32_t base = 0, step = 0, count = 1;
    const uint8_t* data = nullptr;
    uint64_t value(uint32_t i, uint64_t single) const { return data ? (base + i * step) | data[i] : single; }
};

struct LockstepTrace {
    std::atomic<uint64_t> wakeNs{0};
    uint64_t observedNs = 0;
    uint64_t syncs = 0, wakeToObserveNs = 0, observeToPublishNs = 0, cycles = 0, releasedSeq = 0;
    // LQEMU (docs/85): o que pôs o horizonte de cada sincronização. 0 o teto, 1 o poll, 2 o refresh isolado, 3 qualquer
    // evento (interrupção armada), 8+kind um despertar de módulo, 24+kind um despertar rígido de módulo, 40 um evento do circuito
    std::array<uint64_t, 48> source{};
};
LockstepTrace g_lockstepTrace;

// Lido uma vez: consultado a cada escrita de GPIO e a cada transaÃ§Ã£o I2C do VNEXT_B, e getenv no
// CRT do Windows varre o bloco de ambiente inteiro (mesmo achado de analogTraceEnabled no adaptador).
bool vnextTraceEnabled() {
    static const bool enabled = [] {
        const char* value = std::getenv("LASECSIMUL_VNEXT_TRACE");
        return value && *value && std::strcmp(value, "0") != 0;
    }();
    return enabled;
}

// Flags do BATCH (byte 1 do envelope): START 1, fim lÃ³gico da transaÃ§Ã£o 2 (STOP *ou* END -- a
// fronteira em que os modelos de dispositivo do fast path consolidam), READ 4; e para o caminho
// elÃ©trico: a lista termina num STOP de verdade 8 (END segura o barramento, sem STOP no fio) e o
// mestre dÃ¡ NACK no Ãºltimo byte lido 16 (ACK_VAL do Ãºltimo READ). Ver esp32_i2c.c no fork QEMU.

// MÃ³dulos cujos despertares sÃ³ mexem em saÃ­das deste MCU (e no snapshot de GPIO_IN): eventos suaves
// do lockstep. O I2C fica de fora -- cada fase publica o estado do barramento para o QEMU (C2A).
bool lockstepSoftModule(ModuleKind kind) {
    // Timer: o PCNT do ESP32 -- o despertar sÃ³ confirma uma borda filtrada no contador, que o QEMU lÃª
    // pelo snapshot; com um evento armado todo evento jÃ¡ Ã© rÃ­gido (LSDN_GUEST_INTERRUPT_ARMED).
    return kind == ModuleKind::Spi || kind == ModuleKind::Pwm || kind == ModuleKind::Usart ||
           kind == ModuleKind::Timer;
}

// LASECSIMUL_LOCKSTEP_SOFT=0: toda borda vale como rÃ­gida (diagnÃ³stico; mesmo resultado, mais lento).
bool lockstepSoftEventsEnabled() {
    static const bool enabled = [] {
        const char* value = std::getenv("LASECSIMUL_LOCKSTEP_SOFT");
        return !(value && std::strcmp(value, "0") == 0);
    }();
    return enabled;
}

} // namespace

McuComponent::CallbackState::CallbackState() {
    const char* configured = std::getenv("LASECSIMUL_MCU_POLL_WAIT_TIMEOUT_MS");
    if (configured && *configured) {
        char* end = nullptr;
        const long parsed = std::strtol(configured, &end, 10);
        if (end && *end == '\0' && parsed >= 1 && parsed <= 50) {
            boundedWaitTimeoutMs = static_cast<uint32_t>(parsed);
        } else {
            std::fprintf(stderr,
                         "[LasecSimul] invalid LASECSIMUL_MCU_POLL_WAIT_TIMEOUT_MS='%s'; using 5ms\n",
                         configured);
        }
    }
    stopEvent = qemu::createHostEvent();
    if (stopEvent == qemu::kNoHostEvent) throw std::runtime_error("MCU poll stop event creation failed");
}

McuComponent::CallbackState::~CallbackState() {
    qemu::closeHostEvent(doorbell);
    qemu::closeHostEvent(stopEvent);
}

uint64_t McuComponent::lockstepProvenNs() const {
    return std::max(m_vnextBHeartbeatWatermarkNs.load(std::memory_order_acquire),
                    m_lockstepPrefetchNs.load(std::memory_order_acquire));
}

std::optional<uint64_t> McuComponent::lockstepLimitNs() const {
    if (!m_controller.lockstep()) return std::nullopt;
    return vnextEventTimeNs(m_qemuTimeOriginNs.load(std::memory_order_relaxed), lockstepProvenNs());
}

std::optional<uint64_t> McuComponent::lockstepWaitNs() const {
    if (!m_controller.lockstep()) return std::nullopt;
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    if (!m_controller.lockstep() || !m_controller.vnextBActive()) return std::nullopt;
    if (m_lockstepObservedSyncSeq.load(std::memory_order_acquire) == m_lockstepSatisfiedSeq) return std::nullopt;
    return lockstepLimitNs();
}

void McuComponent::requestLockstepReport(uint64_t coreNs) {
    if (!m_controller.lockstep()) return;
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    if (!m_controller.lockstep() || !m_controller.vnextBActive()) return;
    const uint64_t originNs = m_qemuTimeOriginNs.load(std::memory_order_relaxed);
    if (coreNs <= originNs) return;
    const uint64_t artifactNs = coreNs - originNs;
    if (artifactNs == m_lockstepReportAskedNs) return;
    if (m_controller.vnextBAttachment().requestReport(artifactNs)) m_lockstepReportAskedNs = artifactNs;
}

void McuComponent::addLockstepPeerWait(uint64_t hostNs) {
    if (!m_controller.lockstep()) return;
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    if (m_controller.lockstep() && m_controller.vnextBActive()) m_controller.vnextBAttachment().addPeerWait(hostNs);
}

void McuComponent::serviceArtifact() {
    if (!m_controller.lockstep()) return;
    std::vector<DeferredSchedulerCall> schedulerCalls;
    {
        std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
        if (!m_controller.lockstep() || !m_controller.vnextBActive()) return;
        qemu::VnextBAttachment& attachment = m_controller.vnextBAttachment();
        const qemu::VnextBAttachment::Activity activity = attachment.activity();
        if (!artifactWorthServicing(activity)) return;
        // Uma mudanca ja' despachada espera o stamp: as proximas saem no poll que ele continua.
        if (m_changeAwaitingStamp) {
            m_scheduler.markDirty(m_componentIndex);
            return;
        }
        m_artifactActivity = activity.stamp;
        m_artifactState = activity.state;
        m_artifactEager = false;
        if (const auto safeNs = attachment.lockstepSafeTimeNs()) qemu::advanceMonotonicNs(m_lockstepPrefetchNs, *safeNs);
        pollAndDispatchPendingEvents(m_scheduler.nowNs(), &schedulerCalls);
        if (m_changeAwaitingStamp) m_scheduler.markDirty(m_componentIndex);
    }
    for (auto& call : schedulerCalls) call();
}

bool McuComponent::artifactHasNews() {
    if (!m_controller.lockstep()) return false;
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    return m_controller.lockstep() && m_controller.vnextBActive() &&
           artifactWorthServicing(m_controller.vnextBAttachment().activity());
}

bool McuComponent::caughtUpWithArtifact() {
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    if (!m_controller.lockstep() || !m_controller.vnextBActive()) return true;
    const std::optional<uint64_t> limitNs = lockstepLimitNs();
    return m_controller.vnextBAttachment().activity().stamp == m_artifactActivity && !m_changeAwaitingStamp &&
           (!limitNs || m_scheduler.nowNs() >= *limitNs);
}

bool McuComponent::isolatedVoltagesStale() const {
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    return m_isolatedVoltageStale;
}

bool McuComponent::artifactWorthServicing(const qemu::VnextBAttachment::Activity& activity) const {
    static const uint64_t batchNs = [] {
        const char* text = std::getenv("LASECSIMUL_LOCKSTEP_BATCH_NS");
        return text && *text ? std::strtoull(text, nullptr, 10) : 10'000ull;
    }();
    if (activity.stamp == m_artifactActivity) return false;
    return m_artifactEager || activity.backlog || activity.state != m_artifactState ||
           activity.syncSeq != m_lockstepSatisfiedSeq || activity.provenNs >= lockstepProvenNs() + batchNs;
}

bool McuComponent::driveArtifact() {
    return m_controller.vnextBActive() && m_controller.vnextBAttachment().drive();
}

void McuComponent::watchArtifact(bool awake) {
    if (!m_controller.lockstep()) return;
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    if (!awake) m_artifactEager = true;
    if (m_controller.lockstep() && m_controller.vnextBActive()) m_controller.vnextBAttachment().setCoreAwake(awake);
}

double McuComponent::lockstepCpuDilation() const {
    return m_controller.lockstep() ? m_controller.vnextBAttachment().artifactCpuDilation() : 1.0;
}

std::optional<uint64_t> McuComponent::lockstepGrantedUntilNs() const {
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    if(!m_controller.lockstep() || !m_controller.vnextBActive() || m_lockstepPublishedHorizonNs==UINT64_MAX)
        return std::nullopt;
    const uint64_t origin=m_qemuTimeOriginNs.load(std::memory_order_relaxed);
    return m_lockstepPublishedHorizonNs>UINT64_MAX-origin ? UINT64_MAX : origin+m_lockstepPublishedHorizonNs;
}

std::optional<uint64_t> McuComponent::lockstepIssuedUntilNs() const {
    if(!m_controller.lockstep())return std::nullopt;
    const uint64_t origin=m_qemuTimeOriginNs.load(std::memory_order_relaxed);
    const uint64_t proven=lockstepProvenNs();
    const uint64_t absolute=proven>UINT64_MAX-origin ? UINT64_MAX : origin+proven;
    const uint64_t issued=m_lockstepIssuedUntilNs.load(std::memory_order_acquire);
    if(!issued && !absolute)return std::nullopt;
    return std::max(issued,absolute);
}

void McuComponent::publishLockstepTime(uint64_t nowNs, uint64_t nextEventNs, uint64_t nextHardEventNs,
                                       uint64_t peersProvenNs, std::optional<uint64_t> scheduleNs,
                                       uint64_t consumerLimitNs) {
    if (!m_controller.lockstep()) return;
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    if (!m_controller.vnextBActive() || !m_controller.lockstep()) return;
    // O C2A publicado neste ciclo (aqui e no stamp/eventos) espera a campainha; qualquer saÃ­da
    // abaixo a toca uma vez, mesmo sem tempo novo para publicar.
    struct FlushSignalOnExit {
        qemu::VnextBAttachment& attachment;
        ~FlushSignalOnExit() { attachment.flushSignal(); }
    } flushOnExit{m_controller.vnextBAttachment()};
    // Entradas antes do tempo: o QEMU consome o C2A ao soltar as vCPUs, entÃ£o uma borda que o
    // circuito produziu neste instante chega ao guest neste mesmo instante.
    // O eco e' do ultimo pedido visto ANTES de entregar. Um pedido que chega depois quer tambem o que nao coube no
    // anel agora: ecoado aqui, o QEMU seguia sem os ultimos bytes de um SPI, que so' iam na volta seguinte.
    const uint64_t syncSeq = m_lockstepObservedSyncSeq.load(std::memory_order_acquire);
    publishVnextBGpioInputsLocked();
    const uint64_t originNs = m_qemuTimeOriginNs.load(std::memory_order_relaxed);
    const uint64_t limitNs = vnextEventTimeNs(originNs, lockstepProvenNs());
    // Tudo atÃ© doneNs estÃ¡ processado: o instante atual, nunca alÃ©m do que o QEMU provou, e antes
    // de qualquer evento que ainda espera na fila.
    uint64_t doneNs = std::min(nowNs, limitNs);
    if (nextEventNs <= doneNs) {
        if (nextEventNs <= originNs) return;
        doneNs = nextEventNs - 1;
    }
    if (doneNs < originNs) return;
    const uint64_t timeNs = doneNs - originNs;
    // Dois horizontes, ambos Ã  frente de doneNs (nextEventNs > doneNs aqui, e o prÃ³ximo evento
    // rÃ­gido nunca vem antes do prÃ³ximo evento):
    //  - de entrada: o prÃ³ximo evento de qualquer tipo pode mover um pad -- uma leitura de GPIO_IN
    //    a partir dele sincroniza;
    //  - rígido: o guest não passa dele sem sincronizar. Eventos suaves (LockstepSync::Soft: todo evento
    //    do circuito -- fontes, blocos de controle, PLC, Python, HART, Modbus, plugins -- e as bordas
    //    que só mexem em saídas deste MCU: SPI, LEDC, UART TX) ficam de fora enquanto nenhum pino tiver
    //    interrupção armada -- sem interrupção, o guest só vê uma borda lendo um periférico de entrada,
    //    e a leitura sincroniza. Com uma armada, qualquer borda pode chegar a ela pelo circuito e vale
    //    como rígida.
    // Teto comum: o quantum e, com outros MCUs em lockstep, o ponto atÃ© onde eles jÃ¡ chegaram.
    uint64_t capNs = timeNs + (m_controller.vnextBAttachment().artifactMinor() >= 3 ? kLockstepQuietQuantumNs
                                                                                    : kLockstepQuantumNs);
    // Fase C (docs/85, ABI 3.12): o quanto o adaptador diz que um sinal de outro MCU leva para chegar ao firmware sem ele pedir
    // (o fim de um quadro de UART); nada chega assim: sem teto pelos outros. Com um atraso assim, a conta parte do instante do
    // Core, nao do que os outros provaram: um outro MCU pode ter publicado um quadro que o Core ainda nao processou (ele anda a
    // frente), e o quadro que este ainda nao viu comeca, no mais cedo, onde o Core esta' (medido: ancorado nos outros, os bytes
    // chegavam um bit atrasados). Na hora (uma interrupcao armada): a folga de sempre sobre os outros.
    const std::optional<uint64_t> epoch = m_adapter->stateEpoch();
    if (!epoch || m_peerLookaheadEpoch != epoch) {
        const std::optional<uint64_t> lookahead = m_adapter->peerLookaheadNs();
        m_peerLookaheadNs = lookahead && *lookahead == UINT64_MAX ? UINT64_MAX
                          : std::max<uint64_t>(lookahead.value_or(0), kLockstepPeerLookaheadNs);
        m_peerLookaheadEpoch = epoch;
    }
    if (peersProvenNs != UINT64_MAX && peersProvenNs >= originNs && m_peerLookaheadNs != UINT64_MAX)
        capNs = std::min(capNs, m_peerLookaheadNs > kLockstepPeerLookaheadNs
                                    ? timeNs + m_peerLookaheadNs
                                    : std::max(peersProvenNs - originNs, timeNs) + kLockstepPeerLookaheadNs);
    const auto toArtifact = [&](uint64_t coreNs) {
        return coreNs == UINT64_MAX ? capNs : std::min(coreNs - originNs, capNs);
    };
    // A consumer deadline is a resource bound, independently of IRQs and the
    // soft-event optimization. It cannot retract time already processed.
    const uint64_t consumerHorizonNs=consumerLimitNs==UINT64_MAX ? UINT64_MAX :
        std::max(timeNs,consumerLimitNs>originNs ? consumerLimitNs-originNs : uint64_t{0});
    const uint64_t inputHorizonNs = std::min(toArtifact(nextEventNs),consumerHorizonNs);
    const uint64_t analogHorizonNs = m_analogHoldsUntilNs == UINT64_MAX ? UINT64_MAX : m_analogHoldsUntilNs - std::min(m_analogHoldsUntilNs, originNs);
    // Sem interrupção armada o guest só para no próximo despertar rígido DELE: antes era o de qualquer MCU da sessão, e
    // cada byte de I2C de uma placa segurava as outras.
    (void)nextHardEventNs;
    // Com uma interrupcao armada, todo evento que pode chegar a uma entrada de MCU; os quietos (ABI 3.12), nao.
    const uint64_t loudNs = std::max(nextEventNs, m_scheduler.nextLoudEventSnapshotNs());
    const uint64_t horizonNs = std::min(consumerHorizonNs,toArtifact(!lockstepSoftEventsEnabled() ? nextEventNs
                                          : (m_guestInputFlags & LSDN_GUEST_INTERRUPT_ARMED) != 0 ? loudNs
                                                                                                  : std::max(ownNextHardEventNs(), nextEventNs)));
    if (lockstepTraceEnabled()) ++g_lockstepTrace.cycles;
    if (syncSeq == m_lockstepPublishedSeq && timeNs == m_lockstepPublishedTimeNs &&
        horizonNs == m_lockstepPublishedHorizonNs && inputHorizonNs == m_lockstepPublishedInputHorizonNs &&
        analogHorizonNs == m_lockstepPublishedAnalogHorizonNs) return;
    if (lockstepTraceEnabled() && syncSeq != g_lockstepTrace.releasedSeq && timeNs >= m_vnextBHeartbeatWatermarkNs.load()) {
        g_lockstepTrace.releasedSeq = syncSeq;
        auto& t = g_lockstepTrace;
        const uint64_t now = steadyNowNs();
        ++t.syncs;
        {
            const uint64_t artifactHorizon = horizonNs + originNs;
            size_t source = 0;
            if (!lockstepSoftEventsEnabled() || (m_guestInputFlags & LSDN_GUEST_INTERRUPT_ARMED) != 0) source = horizonNs < capNs ? 3 : 0;
            else if (horizonNs >= capNs) source = 0;
            else if (m_pollWakeup.hard && m_pollWakeup.armedNs == artifactHorizon) source = 1;
            else if (m_isolatedRefresh.hard && m_isolatedRefresh.armedNs == artifactHorizon) source = 2;
            else {
                source = 40;
                for (size_t i = 0; i < m_modules.size(); ++i) {
                    if (m_moduleWakeups[i].hard && m_moduleWakeups[i].armedNs == artifactHorizon) source = 8 + static_cast<size_t>(m_modules[i]->kind());
                    else if (m_moduleHardWakeups[i].hard && m_moduleHardWakeups[i].armedNs == artifactHorizon) source = 24 + static_cast<size_t>(m_modules[i]->kind());
                    if (source != 40) break;
                }
            }
            ++t.source[source];
            // LASECSIMUL_HORIZON_LOG=N: N sincronizações seguidas, a partir de 1 s de tempo do chip
            static const uint64_t logCount = [] { const char* v = std::getenv("LASECSIMUL_HORIZON_LOG"); return v ? std::strtoull(v, nullptr, 10) : 0ull; }();
            static uint64_t logged = 0;
            if (logCount && timeNs >= 1'000'000'000ull && logged < logCount) {
                ++logged;
                std::fprintf(stderr, "[HORIZON] seq=%llu qemu_parou=%llu core=%llu horizonte=%llu (+%lld) fonte=%zu\n",
                             static_cast<unsigned long long>(syncSeq), static_cast<unsigned long long>(limitNs - originNs),
                             static_cast<unsigned long long>(timeNs), static_cast<unsigned long long>(horizonNs),
                             static_cast<long long>(horizonNs) - static_cast<long long>(timeNs), source);
            }
        }
        t.observeToPublishNs += now - t.observedNs;
        if ((t.syncs & (t.syncs - 1)) == 0 || t.syncs % 65536 == 0)
            std::fprintf(stderr, "[LOCKSTEP_CORE] syncs=%llu avg_wake_to_observe_ns=%llu avg_observe_to_publish_ns=%llu hook_calls=%llu "
                                 "time_ms=%.1f schedule_ms=%.1f cpu_dilation=%.3f\n",
                         static_cast<unsigned long long>(t.syncs),
                         static_cast<unsigned long long>(t.wakeToObserveNs / t.syncs),
                         static_cast<unsigned long long>(t.observeToPublishNs / t.syncs),
                         static_cast<unsigned long long>(t.cycles), static_cast<double>(timeNs) / 1e6,
                         scheduleNs ? static_cast<double>(*scheduleNs - std::min(*scheduleNs, originNs)) / 1e6 : -1.0,
                         m_controller.vnextBAttachment().artifactCpuDilation());
        if (t.syncs % 65536 == 0) {
            static const char* const kKinds[] = {"gpio", "iomux", "i2c", "spi", "usart", "timer", "reset", "adc", "pwm"};
            std::string line = "[LOCKSTEP_CORE] horizonte por:";
            for (size_t i = 0; i < t.source.size(); ++i) {
                if (!t.source[i]) continue;
                const std::string name = i == 0 ? "teto" : i == 1 ? "poll" : i == 2 ? "refresh" : i == 3 ? "qualquer-evento"
                                       : i == 40 ? "evento" : i >= 24 && i < 33 ? std::string("rigido-") + kKinds[i - 24]
                                       : i >= 8 && i < 17 ? std::string("modulo-") + kKinds[i - 8] : std::to_string(i);
                line += " " + name + "=" + std::to_string(t.source[i]);
            }
            std::fprintf(stderr, "%s\n", line.c_str());
        }
    }
    m_lockstepPublishedSeq = syncSeq;
    m_lockstepPublishedTimeNs = timeNs;
    m_lockstepPublishedHorizonNs = horizonNs;
    m_lockstepPublishedInputHorizonNs = inputHorizonNs;
    m_lockstepPublishedAnalogHorizonNs = analogHorizonNs;
    // Onde a simulaÃ§Ã£o deveria estar pelo relÃ³gio real, na linha do tempo do artefato (0 = sem pacing).
    const uint64_t scheduleArtifactNs = scheduleNs && *scheduleNs > originNs ? *scheduleNs - originNs : 0;
    // O QEMU espera sÃ³ por isto: eco da syncSeq e Core no instante que ela pediu (<= limitNs). Depois
    // que um eco jÃ¡ no limite a acordou, republicar horizonte ou ritmo da mesma sequÃªncia nÃ£o muda o
    // que ela espera: sem campainha (SetEvent custava ~1,5% da thread do Scheduler). A sequÃªncia tem
    // de ser a mesma de antes da leitura do limite -- senÃ£o o limite pode ser anterior ao pedido dela.
    // LQEMU P2 (docs/85, etapa 3): no tempo real, um QEMU parado no horizonte só segue quando o horizonte anda uma
    // passada (LASECSIMUL_LOCKSTEP_STRIDE_US, 2 ms; o QEMU lê a mesma variável). Tocar a campainha a cada passo do ritmo do
    // tempo real (~0,4 ms) acordava a thread principal dele até 10 mil vezes por segundo, para nada. A resposta ao pedido
    // (doneNs >= limitNs) toca sempre.
    static const uint64_t kStrideNs = [] {
        const char* text = std::getenv("LASECSIMUL_LOCKSTEP_STRIDE_US");
        return text && *text ? static_cast<uint64_t>(std::max(0, std::atoi(text))) * 1000u : uint64_t{2'000'000};
    }();
    const bool waited = syncSeq != m_lockstepSatisfiedSeq;
    const bool stepped = horizonNs < m_lockstepSignaledHorizonNs || horizonNs >= m_lockstepSignaledHorizonNs + kStrideNs;
    // Só no tempo real (com ritmo): no ritmo livre o QEMU ocupado segue cada passo do horizonte.
    const bool pacing = scheduleArtifactNs != 0;
    const bool signal = waited && (kStrideNs == 0 || !pacing || doneNs >= limitNs || stepped);
    if (signal) m_lockstepSignaledHorizonNs = horizonNs;
    m_controller.vnextBAttachment().publishCoreTime(syncSeq, timeNs, horizonNs, inputHorizonNs, analogHorizonNs, scheduleArtifactNs, signal);
    const uint64_t absoluteHorizon=horizonNs>UINT64_MAX-originNs ? UINT64_MAX : originNs+horizonNs;
    uint64_t issued=m_lockstepIssuedUntilNs.load(std::memory_order_relaxed);
    while(issued<absoluteHorizon && !m_lockstepIssuedUntilNs.compare_exchange_weak(
        issued,absoluteHorizon,std::memory_order_release,std::memory_order_relaxed)) {}
    if (doneNs >= limitNs) m_lockstepSatisfiedSeq = syncSeq;
}

std::optional<uint64_t> McuComponent::pacingPositionNs() const {
    const uint64_t ps = m_latestVirtualTimePs.load(std::memory_order_relaxed);
    const uint64_t appliedPositionLegacy =
        ps == 0 ? 0 : qemuEventTimeNs(
                            m_qemuTimeOriginNs.load(std::memory_order_relaxed), ps);
    // PLAN_MTTCG_VNEXT_B_CAUSALITY.md section 10.5: VNEXT_B's applied position. Stored raw
    // (session-relative, see the store site's comment) and origin-adjusted here at read time,
    // the same convention as the legacy field just above -- only one of the two transports is
    // ever active for a given session, so the other's field simply stays 0 and max() picks the
    // live one.
    const uint64_t vnextBNs = m_latestVnextBVirtualTimeNs.load(std::memory_order_relaxed);
    const uint64_t appliedPositionVnextB =
        vnextBNs == 0 ? 0 : vnextEventTimeNs(m_qemuTimeOriginNs.load(std::memory_order_relaxed), vnextBNs);
    const uint64_t appliedPosition =
        appliedPositionLegacy > appliedPositionVnextB ? appliedPositionLegacy : appliedPositionVnextB;
    const uint64_t pendingPosition =
        m_nextPendingEventNs.load(std::memory_order_relaxed);
    // R3c heartbeat watermark: proves virtual time elapsed even when the guest produced no
    // lane events at all (legitimately silent -- WFI, no GPIO/I2C). Same raw-stored/
    // origin-adjusted-at-read convention as appliedPositionVnextB above. This is a pacing FLOOR
    // only: it never feeds latestVirtualTimeNs() or the arbiter, and it does not represent any
    // applied/dispatched event.
    const uint64_t heartbeatNs = m_vnextBHeartbeatWatermarkNs.load(std::memory_order_relaxed);
    const uint64_t heartbeatPosition =
        heartbeatNs == 0 ? 0 : vnextEventTimeNs(m_qemuTimeOriginNs.load(std::memory_order_relaxed), heartbeatNs);
    uint64_t safeFrontier =
        appliedPosition > pendingPosition ? appliedPosition : pendingPosition;
    if (heartbeatPosition > safeFrontier) safeFrontier = heartbeatPosition;
    if (safeFrontier == 0) return std::nullopt;
    return safeFrontier;
}

McuComponent::McuComponent(std::unique_ptr<IMcuAdapter> adapter, simulation::Scheduler& scheduler,
                           std::span<const Pin> requestedPins)
    : m_adapter(std::move(adapter)), m_scheduler(scheduler), m_controller(*m_adapter),
      m_callbackState(std::make_shared<CallbackState>()) {
    m_callbackState->owner = this;
    m_modules = m_adapter->createModules();
    m_guestInterface = m_adapter->guestInterface();
    createWakeups();

    const auto pinMap = m_adapter->pinMap();
    m_pins.reserve(pinMap.size());
    for (size_t index = 0; index < pinMap.size(); ++index) {
        // Metadata and subcircuit endpoints may enumerate pins in a different
        // order (JSON objects, for example, sort GPIO10 before GPIO2). Modules
        // are indexed in adapter order: match authoring coordinates by identity,
        // never rename an adapter line using the same positional index.
        const auto requested = std::find_if(requestedPins.begin(), requestedPins.end(),
            [&](const Pin& pin) { return pin.id == pinMap[index].pinId; });
        if (requested != requestedPins.end()) {
            m_pins.push_back(*requested);
            continue;
        }
        m_pins.push_back(Pin{pinMap[index].pinId});
    }
    m_moduleByPin.reserve(pinMap.size());
    for (const PinMapping& mapping : pinMap) {
        QemuModule* resolved = nullptr;
        for (const std::unique_ptr<QemuModule>& module : m_modules) {
            if (module->kind() == mapping.moduleKind && module->index() == mapping.moduleIndex) {
                resolved = module.get();
                break;
            }
        }
        m_moduleByPin.push_back(resolved);
    }
    m_pinBatchByPin.assign(pinMap.size(), kNoPinBatch);
    for (size_t index = 0; index < pinMap.size(); ++index) {
        QemuModule* module = m_moduleByPin[index];
        if (!module || pinMap[index].moduleKind == ModuleKind::Reset) continue; // ver stampResetPin()
        auto batch = std::find_if(m_pinBatches.begin(), m_pinBatches.end(),
                                  [&](const PinBatch& candidate) { return candidate.module == module; });
        if (batch == m_pinBatches.end()) batch = m_pinBatches.insert(m_pinBatches.end(), PinBatch{module});
        m_pinBatchByPin[index] = static_cast<uint32_t>(batch - m_pinBatches.begin());
        batch->pinIndices.push_back(static_cast<uint32_t>(index));
        batch->bitsOrLines.push_back(pinMap[index].bitOrLine);
    }
    for (PinBatch& batch : m_pinBatches) {
        batch.inputBits.reserve(batch.bitsOrLines.size());
        batch.inputVoltages.reserve(batch.bitsOrLines.size());
    }
    m_pinStates.assign(pinMap.size(), 0);
    m_pinStatesEpoch.reset();
    m_wakeupsEpoch.reset();
    m_pinAnalog.assign(pinMap.size(), PinAnalog{});
    for (PinBatch& batch : m_pinBatches) batch.freshStates.assign(batch.bitsOrLines.size(), 0);
    m_wakeupDelayNs.assign(m_modules.size(), QemuModule::kNoWakeup);
    m_wakeupHardDueNs.assign(m_modules.size(), QemuModule::kNoWakeup);
    if(auto* changes=dynamic_cast<lqemu::CheckedPinChanges*>(m_adapter.get());changes && changes->ownsCheckedPins()){
        const std::weak_ptr<CallbackState> weak=m_callbackState;
        auto queued=std::make_shared<std::atomic<bool>>(false);
        auto* scheduler=&m_scheduler;
        changes->setCheckedPinChanges([weak,queued,scheduler]{
            if(queued->exchange(true,std::memory_order_acq_rel))return;
            try{(void)scheduler->submitOwnerTask([weak,queued,scheduler]{
                queued->store(false,std::memory_order_release);
                auto state=weak.lock();if(!state)return;
                bool dirty=false;uint32_t index=0;
                {std::lock_guard lock(state->mutex);if(!state->owner)return;
                    dirty=state->owner->refreshPinStatesLocked();index=state->owner->m_componentIndex;}
                if(dirty)scheduler->markDirty(index);
            });}catch(...){queued->store(false,std::memory_order_release);throw;}
        });
    }
    // m_controller jÃ¡ chamou setMemoryRegions(m_adapter->memoryRegions()) no prÃ³prio construtor.
}

McuComponent::~McuComponent() {
    stopPolling();
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    m_callbackState->owner = nullptr;
    if(auto* changes=dynamic_cast<lqemu::CheckedPinChanges*>(m_adapter.get());changes && changes->ownsCheckedPins())changes->setCheckedPinChanges({});
    if(m_checkedRuntime)m_checkedRuntime->stop();
    m_controller.stop();
}

PluginHealthStatus McuComponent::health() const {
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    if(m_checkedRuntime && m_checkedRuntime->failed())return PluginHealthStatus::Faulted;
    PluginHealthStatus worst = m_adapter->health();
    for (const std::unique_ptr<QemuModule>& module : m_modules) {
        const PluginHealthStatus moduleHealth = module->health();
        if (moduleHealth == PluginHealthStatus::Faulted) return PluginHealthStatus::Faulted;
        if (moduleHealth == PluginHealthStatus::Lagging && worst == PluginHealthStatus::Ok) worst = PluginHealthStatus::Lagging;
    }
    return worst;
}

void McuComponent::onAssignedIndex(uint32_t index) {
    m_componentIndex = index;
}

void McuComponent::startPolling(std::vector<DeferredSchedulerCall>* deferred) {
    // Recargas dentro da mesma timeline reutilizam o callback que jÃ¡ estÃ¡ na fila: ele executarÃ¡
    // contra a arena atual e schedulePollAt() impede duplicatas. Scheduler::reset() Ã© diferente:
    // ele descarta callbacks sem executar onPollEvent(), portanto sua geraÃ§Ã£o monotÃ´nica informa
    // quando a flag local precisa ser liberada e callbacks da timeline anterior invalidados.
    const uint64_t schedulerResetGeneration = m_scheduler.resetGeneration();
    if (m_pollSchedulerResetGeneration != schedulerResetGeneration) {
        m_pollSchedulerResetGeneration = schedulerResetGeneration;
        ++m_pollGeneration;
        m_pollWakeup.forget();
    }
    m_polling.store(true, std::memory_order_release);
    scheduleNextPoll(deferred);
}

void McuComponent::stopPolling() {
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    m_polling.store(false, std::memory_order_release);
    if (!qemu::signalHostEvent(m_callbackState->stopEvent)) {
        std::fprintf(stderr, "[LasecSimul] signaling the MCU poll stop event failed: %lu\n",
                     qemu::lastHostEventError());
    }
}

void McuComponent::bindPollDoorbellLocked(const std::string& arenaName) {
    CallbackState& state = *m_callbackState;
    if (state.expectedDoorbellArenaName.empty()) state.expectedDoorbellArenaName = arenaName;
    else if (state.expectedDoorbellArenaName != arenaName) {
        throw std::runtime_error("MCU poll doorbell cannot be rebound to a different arena name");
    }
    if (state.doorbell != qemu::kNoHostEvent) return;
#ifdef _WIN32
    const std::string utf8Name = arenaName + "-doorbell";
    const int chars = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8Name.c_str(), -1,
                                          nullptr, 0);
    if (chars <= 0) return;
    std::wstring name(static_cast<size_t>(chars), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8Name.c_str(), -1, name.data(), chars);
    SetLastError(ERROR_SUCCESS);
    HANDLE handle = CreateEventW(nullptr, FALSE, FALSE, name.c_str());
    const DWORD error = GetLastError();
    if (!handle) {
        std::fprintf(stderr, "[LasecSimul] I2C doorbell unavailable (%lu); timed fallback active\n",
                     static_cast<unsigned long>(error));
        return;
    }
    if (error == ERROR_ALREADY_EXISTS) {
        std::fprintf(stderr, "[LasecSimul] I2C doorbell name already exists; timed fallback active\n");
        CloseHandle(handle);
        return;
    }
    state.doorbell = handle;
#else
    // Aqui só o Core toca esta campainha: o QEMU avisa o dispatcher do vNext-B, que a toca.
    state.doorbell = qemu::createHostEvent();
#endif
}

void McuComponent::waitForPollWork(const std::shared_ptr<CallbackState>& state) {
    using Status = qemu::HostWaitResult::Status;
    const std::chrono::milliseconds timeout{state->boundedWaitTimeoutMs};
    const std::array<qemu::HostEvent, 2> events{state->stopEvent, state->doorbell};
    const bool hasDoorbell = state->doorbell != qemu::kNoHostEvent;
    if (!hasDoorbell) state->doorbellUnavailableFallbackWaits.fetch_add(1, std::memory_order_relaxed);
    qemu::HostWaitResult result = qemu::waitHostEvents(std::span(events.data(), hasDoorbell ? 2 : 1), timeout);
    if (result.status == Status::Failed && hasDoorbell) {
        state->multiWaitFailedCount.fetch_add(1, std::memory_order_relaxed);
        result = qemu::waitHostEvents(std::span(events.data(), 1), timeout);
        if (result.status != Status::Failed) return;
    }
    switch (result.status) {
    case Status::Signaled:
        if (result.index == 0) {
            state->stopEventWakeCount.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        state->doorbellWakeCount.fetch_add(1, std::memory_order_relaxed);
#ifndef _WIN32
        // No Windows esta campainha é de reset automático. Limpa antes do poll que vem a seguir.
        qemu::clearHostEvent(events[1]);
#endif
        return;
    case Status::Timeout:
        state->normalTimeoutCount.fetch_add(1, std::memory_order_relaxed);
        return;
    case Status::Failed:
        state->singleStopWaitFailedCount.fetch_add(1, std::memory_order_relaxed);
        state->level3SleepFallbackCount.fetch_add(1, std::memory_order_relaxed);
        std::this_thread::sleep_for(timeout);
    }
}

void McuComponent::wakePollWorkerLocked() {
    // Sem campainha a thread acorda no timeout limitado de waitForPollWork().
    qemu::signalHostEvent(m_callbackState->doorbell);
}

void McuComponent::onSettleFinished() {
    if (!m_changeAwaitingSettle.load(std::memory_order_acquire) ||
        !m_changeAwaitingSettle.exchange(false, std::memory_order_acq_rel)) return;
    // A campainha Ã© trocada sob este mutex (bindPollDoorbellLocked/stopFirmware).
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    wakePollWorkerLocked();
}

void McuComponent::scheduleNextPoll(std::vector<DeferredSchedulerCall>* deferred, bool schedulerLockHeld) {
    // +1ns (nÃ£o `nowNs()` cru): quando chamado de dentro de `onPollEvent()` sem o Scheduler
    // rodando em background (`isRunning()==false` -- driver sÃ­ncrono via `step()`/testes), um
    // evento reagendado EXATAMENTE no instante atual Ã© reprocessado na MESMA passada de
    // `runUntil()` (o laÃ§o interno consome qualquer evento com `timeNs <= nextTime`, e `m_nowNs`
    // nunca avanÃ§a processando um evento no MESMO instante) -- livelock genuÃ­no, `m_nowNs` nunca
    // avanÃ§a, achado do diagnÃ³stico "QEMU manda sinal mas vem como pulso e nÃ£o retÃ©m": mascarado
    // atÃ© aqui sÃ³ porque o reset fantasma do EN/RST (ver `m_resetPinObserved`) fechava a arena
    // antes deste laÃ§o rodar. O +1ns Ã© imperceptÃ­vel pro caso normal (`startPolling()`, chamado
    // fora de `runUntil()`) e garante que `m_nowNs` sempre progride, entÃ£o o laÃ§o termina.
    schedulePollAt(m_scheduler.nowNs() + 1, deferred, schedulerLockHeld);
}

void McuComponent::schedulePollAt(uint64_t timeNs, std::vector<DeferredSchedulerCall>* deferred,
                                   bool schedulerLockHeld) {
    if (m_pollWakeup.armedNs != QemuModule::kNoWakeup) {
        if (timeNs >= m_pollWakeup.dueNs) return;
        /* Um mailbox sincrono (I2C burst) pode chegar enquanto ha' um poll marcado para um evento normal futuro.
         * Ele precisa preemptar esse prazo: o QEMU nao pode avancar ate' receber a resposta, portanto esperar o
         * evento futuro cria um bloqueio circular com o pacing. */
        ++m_pollGeneration;
    }
    // O poll entrega ao guest o que o Core respondeu (I2C, eventos da arena): rigido, o guest para
    // exatamente nele (ver LockstepSync -- fora do MCU todo evento e' suave).
    arm(m_pollWakeup, timeNs, schedulerLockHeld && !deferred ? std::max(timeNs, m_scheduler.nowNs()) : timeNs,
        simulation::LockstepSync::Hard, schedulerLockHeld, deferred);
}

void McuComponent::onPollEvent() {
    if (m_scheduler.isRunning()) {
        // PERF-12: com um worker de verdade rodando em background, o busy-wait "sem evento ainda"
        // sai da thread do Scheduler (onde travava TODOS os outros MCUs/settle atrÃ¡s dele na fila,
        // ver docs/33-plano-revisao-arquitetural-core.md secao 5.3) e vai para uma thread dedicada
        // por MCU -- ela mesma despacha eventos prontos (sob o mesmo m_callbackState->mutex que jÃ¡
        // serializa contra stamp()) e devolve o controle pra cÃ¡ via schedulePollAt() assim que
        // encontra um evento futuro, exatamente como o caminho sÃ­ncrono abaixo jÃ¡ fazia.
        //
        // Achado 2026-07-23 (janela entre "Scheduler alcanÃ§ou o timestamp agendado" e "a thread de
        // poll recÃ©m-criada rodou pela primeira vez"): este callback roda na prÃ³pria thread do
        // Scheduler, com Scheduler::m_mutex JÃ SOLTO (ver processNextEventLocked: unlock ->
        // callback() -> lock) -- entÃ£o Ã© seguro despachar aqui, direto, ANTES de delegar a thread
        // dedicada. Sem isto, startBackgroundPollThreadIfNeeded() sÃ³ CRIA a thread e retorna na
        // hora (nÃ£o espera ela rodar nem uma vez) -- o laÃ§o de runUntil() (nada mais dirty pra
        // assentar ainda) ficava livre pra avanÃ§ar m_nowNs por cima de eventos SEGUINTES do MESMO
        // MCU antes da thread recÃ©m-criada sequer ganhar sua primeira fatia de CPU do SO pra
        // despachar o evento atual. Despachar aqui, sÃ­ncrono, fecha essa janela pro evento que JÃ
        // SABEMOS estar pronto agora (Ã© por isso que este callback disparou); a thread dedicada
        // assume sÃ³ o que sobrar (evento futuro ainda nÃ£o vencido, ou nada). Ressalva honesta: essa
        // janela Ã© real e esta correÃ§Ã£o a fecha, mas NÃƒO Ã© a causa do GPIO13 travado em LOW visto
        // com firmware real. A causa foi o ACK de um SIM_FREQ do slot legado avanÃ§ando uma escrita
        // recÃ©m-chegada na fila; ver dispatchArenaEvent()/QemuArenaEvent::fromQueue.
        while (m_polling.load(std::memory_order_acquire) && pollStepLocked() == PollStep::DispatchedReady) {
        }
        startBackgroundPollThreadIfNeeded();
        return;
    }
    // Sem worker em background (driver sÃ­ncrono via step()/runUntil(), ex: testes) -- mesma
    // ressalva de sempre: uma thread dedicada aqui nÃ£o teria quem drenar m_events por conta prÃ³pria,
    // entÃ£o mantÃ©m o comportamento de sempre (reagenda +1ns e devolve o controle pro chamador
    // sÃ­ncrono em vez de bloquear esperando um evento que sÃ³ chega quando ELE avanÃ§ar o relÃ³gio).
    qemu::QemuArenaBridge& arena = m_controller.arenaBridge();
    while (m_polling.load(std::memory_order_acquire) && arena.isOpen()) {
        const PollStep step = pollStepLocked();
        if (step == PollStep::DeferredFuture) return;
        if (step == PollStep::NoEvent) {
            scheduleNextPoll();
            return;
        }
        // DispatchedReady: a prÃ³xima iteraÃ§Ã£o agrupa aÃ§Ãµes do mesmo timestamp.
    }
}

McuComponent::PollStep McuComponent::pollStepLocked(std::vector<DeferredSchedulerCall>* deferred) {
    qemu::QemuArenaBridge& arena = m_controller.arenaBridge();
    const uint64_t traceExecId = m_controller.runtimeIdentity().sessionExecutionId;
    if (m_controller.vnextBActive()) {
        return pollAndDispatchPendingEvents(m_scheduler.nowNsUnlocked(), deferred);
    }
    if (arena.pollI2cBurst()) {
        {
            const QueueSnap qs = snapshotQueue(arena);
            diag::trace(diag::ConsumerTraceEvent::D2_ReadIndexObserved, traceExecId, qs.writeIndex,
                        qs.readIndex, /*opcode=*/0xFFFFFFFFu /* I2C burst peek */);
        }
        /* Achado 2026-08-27 (investigaÃ§Ã£o TG0WDT_SYS_RESET): arena.pollI2cBurst() Ã© um peek sem
         * efeito colateral -- nada alÃ©m de completeI2cBurst() consome o pedido. onPollEvent() (thread
         * do prÃ³prio Scheduler, isCurrentThreadWorker()==true) cai no ramo de baixo e despacha
         * sincronamente via processI2cBurstLocked(). Isso Ã© intencional sÃ³ pra fechar a janela de
         * partida ANTES da thread de poll dedicada existir (ver onPollEvent()) -- mas nada impedia
         * essa mesma chamada de continuar disparando em TODO poll subsequente do Scheduler mesmo
         * depois da thread de fundo jÃ¡ estar rodando e ter copiado o MESMO pedido (ainda pendente,
         * porque runBackgroundPollLoop() solta m_callbackState->mutex ANTES de despachar, de
         * propÃ³sito, pra nÃ£o bloquear o mutex durante uma chamada de dispositivo potencialmente
         * lenta -- ver comentÃ¡rio em runBackgroundPollLoop()). As duas threads passavam no mesmo
         * peek antes de qualquer uma publicar completeI2cBurst(), cada uma chamando
         * NativeDeviceProxy::transferI2c() (e portanto o i2c_transfer() do plugin) de forma
         * independente pro mesmo i2cRequestSeq -- violando a invariante do protocolo (um pedido, um
         * dispatch, uma conclusÃ£o autoritativa). `pollThreadRunning` jÃ¡ Ã© o estado de lifecycle
         * existente da thread de fundo (CAS ao nascer, revertido em toda saÃ­da/falha de lanÃ§amento,
         * ver startBackgroundPollThreadIfNeeded()/runBackgroundPollLoop()) -- reutilizado aqui como
         * regra de ownership por-lifecycle em vez de um claim atÃ´mico por-pedido: enquanto ele estÃ¡
         * true, sÃ³ a thread de fundo despacha I2C; a checagem abaixo faz a thread do Scheduler
         * desistir (adiar, nÃ£o descartar) sempre que a de fundo jÃ¡ estiver de pÃ©, preservando o
         * comportamento original de fechar a janela de partida (antes dela existir,
         * `pollThreadRunning` Ã© false e este ramo despacha normalmente). */
        const bool backgroundThreadOwnsI2c =
            m_callbackState->pollThreadRunning.load(std::memory_order_acquire);
        /* Achado 2026-09-28 (rolagem do SSD1306 ~4x mais lenta que no hardware): os dois ramos
         * abaixo reagendavam um poll do Scheduler no MESMO instante enquanto o pedido esperava a
         * thread de fundo. Como o QEMU publica o burst microssegundos depois de a worker drenar a
         * escrita de CTR que o precede, a worker entrava num laÃ§o poll -> pedido pendente -> poll
         * no mesmo nowNs (~700 mil callbacks/s medidos), tomando este mutex a cada volta. A thread
         * de fundo precisa dele para reivindicar e concluir o pedido e ficava faminta (p90 ~4 ms
         * por aquisiÃ§Ã£o, duas por burst); enquanto isso o relÃ³gio elÃ©trico ficava parado, a fila
         * da arena enchia e o firmware via cada transaÃ§Ã£o I2C custar milissegundos. */
        if (m_scheduler.isRunning() && !m_scheduler.isCurrentThreadWorker()) {
            // A thread de fundo perdeu a corrida contra um burst publicado depois da prÃ³pria
            // checagem do mailbox: a prÃ³xima iteraÃ§Ã£o dela o reivindica, sem esperar outra
            // campainha (que o QEMU nÃ£o toca de novo enquanto aguarda esta resposta).
            return PollStep::DispatchedReady;
        }
        if (m_scheduler.isCurrentThreadWorker() && backgroundThreadOwnsI2c) {
            // A thread de fundo conclui o pedido sem a worker; ao terminar ela volta a olhar a
            // fila e agenda o prÃ³ximo poll necessÃ¡rio. NÃ£o reagende nada aqui.
            return PollStep::DeferredFuture;
        }
        if (processI2cBurstLocked()) return PollStep::DispatchedReady;
    }
    // Um instante assentado por mudanÃ§a elÃ©trica, como no VNEXT_B: um lote de escritas atrasadas (QEMU
    // Ã  frente do Core) era despachado inteiro antes de o Scheduler assentar, e um pino que ia a 1 e
    // voltava a 0 nunca existia no circuito. A prÃ³xima mudanÃ§a espera a anterior ser estampada e o
    // settle dela terminar, no mesmo instante: esperar now+1 travava, porque o Scheduler nÃ£o passa do
    // tempo virtual do MCU e o QEMU, com a fila cheia, nÃ£o o avanÃ§a. Na prÃ³pria thread do Scheduler (ou
    // sem a worker) nÃ£o hÃ¡ settle em curso aqui; ao assentar, onSettleFinished() acorda a thread de poll.
    if (m_changeAwaitingSettle.load(std::memory_order_acquire) &&
        (!m_scheduler.isRunning() || m_scheduler.isCurrentThreadWorker()))
        m_changeAwaitingSettle.store(false, std::memory_order_release);
    if (m_changeAwaitingStamp || m_changeAwaitingSettle.load(std::memory_order_acquire)) {
        // Scheduler sÃ­ncrono (testes): sem a thread de poll, o poll seguinte do Scheduler continua.
        if (!m_scheduler.isRunning()) scheduleNextPoll(deferred);
        return PollStep::DeferredFuture;
    }
    const qemu::QemuPollResult result = arena.poll();
    // D2 STAGE 1 (2026-08-29, SHADOW/OBSERVATION ONLY -- see coreProgressNs's doc-comment in
    // qemu_arena_abi.h). Publishes Core's own causal position at the same already-audited
    // arena-observation point this file's diagnostic instrumentation has used for six rounds --
    // no new call site category, bounded to this function's own natural cadence (background poll
    // thread wake / dispatch), never per-Scheduler-iteration. Unconditional (not gated by the
    // LASECSIMUL_MCU_CONSUMER_TRACE diagnostic flag): this is a real protocol field now, not a
    // pure diagnostic probe -- but nothing on the QEMU side may use it to change behavior in this
    // stage; it is observed only.
    arena.publishCoreProgress(m_scheduler.nowNs());
    {
        const QueueSnap qs = snapshotQueue(arena);
        diag::trace(diag::ConsumerTraceEvent::D2_ReadIndexObserved, traceExecId, qs.writeIndex,
                    qs.readIndex,
                    (result.hasEvent && result.event) ? result.event->simuAction : 0xFFFFFFFFu);
        // TEMPORARY (ConsumerTrace investigation, round 2): occupancy alone is NOT the fatal event
        // (round 1 caught two 32/32 instances, both recovered while actively cycling) -- track
        // SUSTAINED pressure instead, cheap/no-I/O per poll (see ConsumerTrace.hpp::updatePressure).
        // The actual dump-on-failure stays at the existing test-level sites (TRAVOU NO MEIO/NAO
        // INICIALIZOU in SessionRestartStressTest.cpp), which already satisfies "immediately on
        // failure/QEMU host-error termination".
        diag::updatePressure(qs.writeIndex - qs.readIndex, diag::monotonicNs(), traceExecId,
                              qs.writeIndex, qs.readIndex);
        // TEMPORARY (ConsumerTrace investigation, round 9): reuses this same observation point to
        // update the shared pressure-phase indicator Scheduler.cpp reads (read-only from its side)
        // to classify nextTime-limiter stats by P0/P1/P2 -- no new call site, no new coupling.
        diag::updatePressurePhaseForTesting(qs.writeIndex - qs.readIndex);
        // TEMPORARY (ConsumerTrace investigation, round 8): healthy-vs-terminal baseline for the
        // specific I2C0 0x3ff53058 write round 7 identified as the terminal blocking entry, plus a
        // general backlog-horizon (head-vs-tail virtual-time span) sample when occupancy is
        // elevated. Both filter/gate internally (traceAddressWatch on regAddr match,
        // traceBacklogHorizon on the existing pressure threshold) -- effectively free when neither
        // condition holds. eventNs for the watch is recomputed here (not reused from below) only
        // because that computation hasn't happened yet at this point in the function.
        if (result.hasEvent && result.event) {
            const uint64_t occNow = qs.writeIndex - qs.readIndex;
            const uint64_t eventNsForWatch =
                qemuEventTimeNs(m_qemuTimeOriginNs.load(std::memory_order_relaxed), result.event->simuTimePs);
            diag::traceAddressWatch(result.event->regAddr, eventNsForWatch, m_scheduler.nowNs(), occNow,
                                     qs.readIndex, qs.writeIndex, result.event->simuTimePs);
            if (occNow >= diag::kPressureOccupancyThreshold) {
                const uint64_t tailPs = tailSimuTimePs(arena, qs.writeIndex, qs.readIndex);
                const uint64_t tailEventNs = qemuEventTimeNs(
                    m_qemuTimeOriginNs.load(std::memory_order_relaxed), tailPs);
                diag::traceBacklogHorizon(occNow, eventNsForWatch, tailEventNs);
            }
        }
    }
    if (!result.hasEvent || !result.event) return PollStep::NoEvent;

    // nowNs() Ã© um snapshot lock-free (m_nowSnapshotNs), nunca toca Scheduler::m_mutex -- seguro
    // chamar segurando m_callbackState->mutex independente de `deferred`.
    const uint64_t eventNs = qemuEventTimeNs(m_qemuTimeOriginNs.load(std::memory_order_relaxed), result.event->simuTimePs);
    const uint64_t nowNs = m_scheduler.nowNs();
    if (eventNs > nowNs) {
        /*
         * A cabeÃ§a futura Ã© uma fronteira segura: o QEMU jÃ¡ chegou a esse timestamp e
         * schedulePollAt() instala um callback exatamente nele. Sem publicar essa fronteira ao
         * pacing, um gap de heartbeat maior que a folga (10,8ms > 5ms reproduzido sob MTTCG)
         * cria um deadlock circular: Scheduler para antes do callback, Core nÃ£o consome a cabeÃ§a,
         * a fila enche e o QEMU nÃ£o publica o heartbeat intermediÃ¡rio que liberaria o teto.
         *
         * NÃ£o altera m_latestVirtualTimePs: mÃ©tricas continuam representando somente eventos
         * aplicados. A cabeÃ§a futura serve apenas para alcanÃ§ar o callback que a aplicarÃ¡.
         */
        const uint64_t previous =
            m_nextPendingEventNs.exchange(eventNs, std::memory_order_relaxed);
        if (previous != eventNs) m_scheduler.notifyAdvanceLimitChanged();
        // MantÃ©m a aÃ§Ã£o na arena e agenda uma Ãºnica entrada exatamente no instante publicado. NÃƒO
        // avanÃ§a m_latestVirtualTimePs aqui -- ver achado 2026-07-23 abaixo: isto sÃ³ Ã© seguro fazer
        // depois de confirmar que o evento estÃ¡ sendo despachado agora, nÃ£o sÃ³ espiado.
        schedulePollAt(eventNs, deferred);
        // TEMPORARY (ConsumerTrace investigation, round 2): the decisive question is WHY nowNs
        // doesn't reach eventNs before the queue stays saturated for ~3s -- record nowNs, eventNs,
        // delta, occupancy, and the just-published m_nextPendingEventNs for every DeferredFuture,
        // plus same-head repeat tracking (see ConsumerTrace.hpp::traceDeferredFuture). previous is
        // read again post-exchange purely for the trace value; exchange() above already applied it.
        {
            const QueueSnap qsAfter = snapshotQueue(arena);
            // TEMPORARY (round 7): resolve the owning module for this head entry's regAddr, same
            // read-only lookup dispatchArenaEvent() already uses -- identifies WHO published it
            // (which device/register), not just its opcode.
            const QemuModule* owningModule = findModule(result.event->regAddr);
            diag::traceDeferredFuture(nowNs, eventNs, qsAfter.writeIndex - qsAfter.readIndex,
                                       qsAfter.readIndex, m_nextPendingEventNs.load(std::memory_order_relaxed),
                                       result.event->simuAction, result.event->regAddr,
                                       owningModule ? static_cast<uint32_t>(owningModule->kind()) : 0xFFFFFFFFu,
                                       owningModule ? owningModule->index() : 0);
        }
        return PollStep::DeferredFuture;
    }
    m_nextPendingEventNs.store(0, std::memory_order_relaxed);
    // Antes de m_latestVirtualTimePs avancar: pacingPositionNs() ja le a origem presa a este evento.
    const uint64_t dispatchNs = anchorLegacyEventTimeLocked(eventNs, nowNs);

    // Achado 2026-07-23 (sincronizaÃ§Ã£o de ritmo): sÃ³ avanÃ§a m_latestVirtualTimePs DEPOIS de
    // confirmar `eventNs <= nowNs()` acima -- ou seja, sÃ³ quando o evento estÃ¡ de fato sendo
    // despachado agora, nÃ£o quando foi meramente espiado (arena.poll() Ã© PEEK, nÃ£o consome; a fila
    // pode ter atÃ© 32 entradas bufferizadas Ã  frente do que foi realmente processado). Fazer isto
    // ANTES do teste acima (versÃ£o original) deixava pacingPositionNs() refletir o timestamp de um
    // evento ainda NÃƒO despachado -- com QEMU bufferizando rÃ¡pido o bastante, isso inflava a
    // posiÃ§Ã£o relatada ao AdvanceLimitFn sem necessidade. Ressalva honesta: esta correÃ§Ã£o Ã© uma
    // melhoria de precisÃ£o real (confirmada sem regressÃ£o no ctest), mas investigaÃ§Ã£o posterior
    // (2026-07-23, ver .spec) mostrou que o salto de Scheduler::nowNs() pro fim da simulaÃ§Ã£o em uma
    // Ãºnica chamada de runUntil() tinha uma causa DIFERENTE e mais simples (MCU com arena aberta
    // mas zero eventos despachados sendo excluÃ­do do cÃ¡lculo do teto em vez de contar como posiÃ§Ã£o
    // 0 -- ver SimulationSession::computeSlowestMcuPositionNs()), e nenhuma das duas explica o
    // travamento de GPIO13 em LOW com firmware real. A causa foi o ACK de um SIM_FREQ do slot
    // legado avanÃ§ando uma entrada da fila sem despachÃ¡-la.
    {
        uint64_t observed = m_latestVirtualTimePs.load(std::memory_order_relaxed);
        bool advanced = false;
        while (result.event->simuTimePs > observed) {
            if (m_latestVirtualTimePs.compare_exchange_weak(observed, result.event->simuTimePs, std::memory_order_relaxed)) {
                advanced = true;
                break;
            }
        }
        if (advanced) m_scheduler.notifyAdvanceLimitChanged();
    }

    {
        const QueueSnap qs = snapshotQueue(arena);
        diag::trace(diag::ConsumerTraceEvent::D3_ProcessBegin, traceExecId, qs.writeIndex, qs.readIndex,
                    result.event->regAddr);
    }
    const bool changed = dispatchArenaEvent(*result.event, dispatchNs);
    {
        const QueueSnap qs = snapshotQueue(arena);
        diag::trace(diag::ConsumerTraceEvent::D4_ProcessEnd, traceExecId, qs.writeIndex, qs.readIndex,
                    result.event->regAddr);
        if (result.event->fromQueue) {
            diag::trace(diag::ConsumerTraceEvent::D5_ReadIndexAdvanced, traceExecId, qs.writeIndex,
                        qs.readIndex, result.event->regAddr);
        }
    }
    if (changed) {
        if (deferred) {
            /*
             * Publique o nivel eletrico atual ANTES de agendar a proxima borda do modulo.
             * No poll em background, ambas as operacoes viram chamadas adiadas executadas sem o
             * callbackState mutex. A ordem antiga era scheduleWakeup -> markDirty: o schedule
             * acordava a worker e, sob carga, ela conseguia executar a proxima borda UART antes de
             * markDirty publicar o start bit. O solver entao via direto o primeiro data bit e o
             * LasecPlot corrompia bytes esporadicamente a 921600 baud. Dirty primeiro garante um
             * settle do nivel presente; so' depois a borda seguinte pode entrar na fila.
             */
            deferred->push_back({&m_scheduler, nullptr, 0, 0, {}, m_componentIndex});
        } else {
            m_scheduler.markDirty(m_componentIndex);
        }
        m_changeAwaitingStamp = true;
    }
    scheduleWakeupsForAllModules(dispatchNs, false, deferred);
    return PollStep::DispatchedReady;
}

bool McuComponent::processI2cBurstLocked() {
    qemu::QemuArenaBridge& arena = m_controller.arenaBridge();
    const std::optional<qemu::QemuI2cBurst> pending = arena.pollI2cBurst();
    if (!pending) return false;
    const uint64_t traceExecId = m_controller.runtimeIdentity().sessionExecutionId;
    {
        const QueueSnap qs = snapshotQueue(arena);
        diag::trace(diag::ConsumerTraceEvent::D3_ProcessBegin, traceExecId, qs.writeIndex, qs.readIndex,
                    pending->sequence);
    }

    std::array<uint8_t, 32> rx{};
    I2cTransferResult result{};
    if (m_i2cTransferHandler && pending->txLen > 0) {
        const bool start = (pending->flags & 1u) != 0;
        const bool read = (pending->flags & 4u) != 0;
        /* ABI 5 sempre transporta o byte de endereÃ§o em tx[0], inclusive em uma continuaÃ§Ã£o sem
         * START. Nesse caso ele Ã© metadado de roteamento e nÃ£o deve chegar ao payload do plugin. */
        const uint32_t payloadOffset = 1u;
        I2cTransfer transfer{};
        transfer.address = static_cast<uint8_t>(pending->tx[0] >> 1);
        transfer.read = read;
        transfer.start = start;
        transfer.stop = (pending->flags & 2u) != 0;
        transfer.txData = pending->tx + payloadOffset;
        transfer.txSize = pending->txLen - payloadOffset;
        transfer.rxData = rx.data();
        transfer.rxSize = pending->rxLen;
        transfer.periodNs = pending->periodNs;
        auto& traceRecorder = lasecsimul::trace::Recorder::instance();
        traceRecorder.setCurrentI2cRequest(pending->sequence);
        traceRecorder.setRuntimeIdentity(m_controller.runtimeIdentity());
        struct I2cTraceContextGuard { lasecsimul::trace::Recorder& r; ~I2cTraceContextGuard() { r.setCurrentI2cRequest(0); r.setRuntimeIdentity({}); } } guard{traceRecorder};
        result = m_i2cTransferHandler(m_componentIndex, pending->bus, transfer);
    }
    uint32_t status = (result.handled ? 1u : 0u) | (result.addressAck ? 2u : 0u);
    arena.completeI2cBurst(pending->sequence, status, result.firstNack,
                           std::span<const uint8_t>(rx.data(), std::min<uint32_t>(result.rxSize, 32)),
                           result.stretchNs);
    {
        const QueueSnap qs = snapshotQueue(arena);
        diag::trace(diag::ConsumerTraceEvent::D4_ProcessEnd, traceExecId, qs.writeIndex, qs.readIndex,
                    pending->sequence);
    }
    auto& tr = lasecsimul::trace::Recorder::instance(); tr.setRuntimeIdentity(m_controller.runtimeIdentity());
    tr.setCurrentI2cRequest(pending->sequence);
    tr.record(lasecsimul::trace::EventType::CoreI2cCompletionPublished, pending->sequence, pending->sequence, m_scheduler.nowNs());
    tr.setCurrentI2cRequest(0); tr.setRuntimeIdentity({});
    return true;
}

void McuComponent::startBackgroundPollThreadIfNeeded() {
    qemu::signalHostEvent(m_callbackState->doorbell);
    bool expected = false;
    if (!m_callbackState->pollThreadRunning.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        return; // jÃ¡ existe uma thread de poll ativa para este MCU -- ela vai pegar o estado atual.
    }
    if (!qemu::clearHostEvent(m_callbackState->stopEvent)) {
        m_callbackState->pollThreadRunning.store(false, std::memory_order_release);
        m_callbackState->pollWorkerLaunchFailed.store(true, std::memory_order_release);
        m_polling.store(false, std::memory_order_release);
        std::fprintf(stderr, "[LasecSimul] clearing the MCU poll stop event failed: %lu\n",
                     qemu::lastHostEventError());
        return;
    }
    std::thread worker;
    try {
        worker = std::thread(&McuComponent::runBackgroundPollLoop, m_callbackState);
    } catch (...) {
        m_callbackState->pollThreadRunning.store(false, std::memory_order_release);
        m_callbackState->pollWorkerLaunchFailed.store(true, std::memory_order_release);
        m_polling.store(false, std::memory_order_release);
        return;
    }
    worker.detach();
    m_callbackState->pollWorkerLaunchFailed.store(false, std::memory_order_release);
}

void McuComponent::runBackgroundPollLoop(std::shared_ptr<CallbackState> state) {
    // Nunca guarda `McuComponent*` fora do escopo do lock abaixo -- `state` (CallbackState) Ã© a
    // Ãºnica coisa que esta thread mantÃ©m viva sozinha; McuComponent pode ser destruÃ­do a qualquer
    // momento entre duas iteraÃ§Ãµes (ver ~McuComponent(), que zera `owner` sob o mesmo mutex antes
    // de qualquer membro ser desalocado).
    // TEMPORARY (ConsumerTrace investigation, see ConsumerTrace.hpp): identify this thread's
    // lifetime and the ONE synchronization primitive that can block D1 (entering the drain
    // section below) -- `state->mutex`, a recursive_mutex also taken by Scheduler::stamp() (see
    // CallbackState doc-comment in the .hpp for the documented lock-order rule). Any acquisition
    // here slower than kWaitThresholdNs is recorded (start/end/duration), without changing the
    // lock type, order, or any other locking behavior -- std::unique_lock is a drop-in RAII
    // equivalent to the std::lock_guard it replaces below.
    constexpr uint64_t kWaitThresholdNs = 5'000'000; // 5ms -- generous vs. the 5ms bounded wait itself
    diag::trace(diag::ConsumerTraceEvent::ThreadStart, 0, 0, 0);
    bool restartAfterExit = false;
    for (;;) {
        diag::trace(diag::ConsumerTraceEvent::D0_Wake, 0, 0, 0);
        PollStep step = PollStep::NoEvent;
        bool stop = false;
        std::optional<qemu::QemuI2cBurst> backgroundI2c;
        I2cTransferHandler backgroundI2cHandler;
        uint32_t backgroundComponentIndex = 0;
        std::vector<DeferredSchedulerCall> deferred;
        {
            const uint64_t lockWaitStartNs = diag::traceEnabled() ? diag::monotonicNs() : 0;
            std::unique_lock<std::recursive_mutex> lock(state->mutex);
            if (diag::traceEnabled()) {
                const uint64_t lockWaitEndNs = diag::monotonicNs();
                if (lockWaitEndNs - lockWaitStartNs > kWaitThresholdNs) {
                    diag::traceWait(0, lockWaitStartNs, lockWaitEndNs, /*ownerThreadIdIfKnown=*/0);
                }
            }
            McuComponent* self = state->owner;
            const uint64_t traceExecId = self ? self->m_controller.runtimeIdentity().sessionExecutionId : 0;
            diag::trace(diag::ConsumerTraceEvent::D1_LoopEnter, traceExecId, 0, 0);
            if (!self || !self->m_polling.load(std::memory_order_acquire)) {
                stop = true;
                restartAfterExit = self != nullptr;
            } else {
                qemu::QemuArenaBridge& arena = self->m_controller.arenaBridge();
                if (!arena.isOpen()) {
                    stop = true;
                    restartAfterExit = true;
                } else if (arena.pollI2cBurst() && self->m_scheduler.isRunning() &&
                           !self->m_scheduler.isCurrentThreadWorker()) {
                    /* NÃ£o agende o mailbox na timeline: o QEMU estÃ¡ bloqueado esperando esta
                     * resposta e pode nÃ£o produzir o evento futuro que liberaria o pacing. Copie
                     * o pedido aqui e execute depois de soltar o mutex do MCU. A topologia Ã©
                     * imutÃ¡vel durante Run e NativeDeviceProxy serializa o prÃ³prio estado. */
                    backgroundI2c = arena.pollI2cBurst();
                    backgroundI2cHandler = self->m_i2cTransferHandler;
                    backgroundComponentIndex = self->m_componentIndex;
                    /* TEMPORARY, minimal diagnostic (TG0WDT_SYS_RESET investigation, 2026-08-27) --
                     * C0: request claimed by the background poll thread, before the handler call.
                     * Uses the existing causal-trace Recorder (LASECSIMUL_CAUSAL_TRACE=detailed),
                     * not a new mechanism -- see CausalTrace.hpp. Remove once concluded. */
                    if (backgroundI2c) {
                        auto& tr = lasecsimul::trace::Recorder::instance();
                        tr.setRuntimeIdentity(self->m_controller.runtimeIdentity());
                        tr.record(lasecsimul::trace::EventType::CoreI2cBurstClaimed,
                                  backgroundI2c->sequence, backgroundI2c->sequence, self->m_scheduler.nowNs());
                        const QueueSnap qs = snapshotQueue(arena);
                        diag::trace(diag::ConsumerTraceEvent::D2_ReadIndexObserved, traceExecId,
                                    qs.writeIndex, qs.readIndex, backgroundI2c->sequence);
                    }
                } else {
                    step = self->pollStepLocked(&deferred);
                    if (step == PollStep::NoEvent && !self->m_scheduler.isRunning()) {
                        // O Scheduler deixou de rodar em background enquanto esperÃ¡vamos (ex: Stop)
                        // -- sÃ³ sai, SEM reagendar. Achado 2026-07-22 (SessionRestartStressTest,
                        // 15/15 ciclos travando pra sempre apÃ³s o primeiro): reagendar aqui via
                        // scheduleNextPoll() (versÃ£o antiga desta linha) deixava m_pollWakeup
                        // preso em `true` para sempre sempre que este ramo disparasse durante
                        // SimulationSession::stopSimulation() -- ela para o Scheduler ANTES de
                        // chamar stopFirmware() (de propÃ³sito: nenhum componente pode voltar a
                        // agendar trabalho enquanto as MCUs sÃ£o encerradas), entÃ£o esta thread podia
                        // flagrar "sem evento + Scheduler parou" bem nessa janela e agendar um
                        // callback num Scheduler prestes a ser resetado. Esse callback Ã© o ÃšNICO
                        // lugar que zera m_pollWakeup (em onPollEvent()) -- mas
                        // Scheduler::reset() (chamado logo depois, em stopSimulation()) descarta a
                        // fila de eventos sem executÃ¡-lo, e a flag ficava presa para sempre: todo
                        // load posterior via startPolling()->scheduleNextPoll()->schedulePollAt()
                        // via a flag presa e desistia silenciosamente, nenhuma thread de poll nunca
                        // mais nascia, o MCU travava pra sempre. Nenhum chamador real de
                        // Scheduler::stop() deixa a arena aberta esperando um "ponto de retomada"
                        // agendado (stopSimulation() sempre tambÃ©m chama stopFirmware()+reset() logo
                        // em seguida) -- sair sem reagendar Ã© seguro e evita a pegadinha.
                        stop = true;
                        restartAfterExit = true;
                    }
                }
            }
        }
        // As chamadas ao Scheduler coletadas acima (markDirty/scheduleEvent/scheduleAt) sÃ³
        // disparam AQUI, com `state->mutex` jÃ¡ solto -- ver doc-comment de DeferredSchedulerCall
        // no .hpp: stamp() (thread do Scheduler) adquire Scheduler::m_mutex e SÃ“ DEPOIS
        // m_callbackState->mutex; segurar as duas ao mesmo tempo na ordem inversa aqui
        // deadlockaria assim que as duas threads se cruzassem no mesmo MCU.
        for (DeferredSchedulerCall& call : deferred) call();

        if (backgroundI2c) {
            diag::trace(diag::ConsumerTraceEvent::D3_ProcessBegin, 0, 0, 0, backgroundI2c->sequence);
            std::array<uint8_t, 32> rx{};
            I2cTransferResult result{};
            if (backgroundI2cHandler && backgroundI2c->txLen > 0) {
                const bool start = (backgroundI2c->flags & 1u) != 0;
                I2cTransfer transfer{};
                transfer.address = static_cast<uint8_t>(backgroundI2c->tx[0] >> 1);
                transfer.read = (backgroundI2c->flags & 4u) != 0;
                transfer.start = start;
                transfer.stop = (backgroundI2c->flags & 2u) != 0;
                transfer.txData = backgroundI2c->tx + 1;
                transfer.txSize = backgroundI2c->txLen - 1;
                transfer.rxData = rx.data();
                transfer.rxSize = backgroundI2c->rxLen;
                transfer.periodNs = backgroundI2c->periodNs;
                auto& traceRecorder = lasecsimul::trace::Recorder::instance();
                traceRecorder.setCurrentI2cRequest(backgroundI2c->sequence);
                traceRecorder.setRuntimeIdentity(state->owner ? state->owner->m_controller.runtimeIdentity() : RuntimeLaunchIdentity{});
                struct I2cTraceContextGuard { lasecsimul::trace::Recorder& r; ~I2cTraceContextGuard() { r.setCurrentI2cRequest(0); r.setRuntimeIdentity({}); } } guard{traceRecorder};
                result = backgroundI2cHandler(backgroundComponentIndex, backgroundI2c->bus, transfer);
            }
            {
                const uint64_t lockWaitStartNs = diag::traceEnabled() ? diag::monotonicNs() : 0;
                std::unique_lock<std::recursive_mutex> lock(state->mutex);
                if (diag::traceEnabled()) {
                    const uint64_t lockWaitEndNs = diag::monotonicNs();
                    if (lockWaitEndNs - lockWaitStartNs > kWaitThresholdNs) {
                        diag::traceWait(0, lockWaitStartNs, lockWaitEndNs, /*ownerThreadIdIfKnown=*/0);
                    }
                }
                McuComponent* self = state->owner;
                if (self && self->m_controller.arenaBridge().isOpen()) {
                    const uint32_t status = (result.handled ? 1u : 0u) |
                                            (result.addressAck ? 2u : 0u);
                    self->m_controller.arenaBridge().completeI2cBurst(
                        backgroundI2c->sequence, status, result.firstNack,
                        std::span<const uint8_t>(rx.data(), std::min<uint32_t>(result.rxSize, 32)),
                        result.stretchNs);
                    auto& tr = lasecsimul::trace::Recorder::instance();
                    tr.setRuntimeIdentity(self->m_controller.runtimeIdentity());
                    tr.setCurrentI2cRequest(backgroundI2c->sequence);
                    tr.record(lasecsimul::trace::EventType::CoreI2cCompletionPublished,
                              backgroundI2c->sequence, backgroundI2c->sequence, self->m_scheduler.nowNs());
                    tr.setCurrentI2cRequest(0); tr.setRuntimeIdentity({});
                    const QueueSnap qs = snapshotQueue(self->m_controller.arenaBridge());
                    diag::trace(diag::ConsumerTraceEvent::D4_ProcessEnd,
                                self->m_controller.runtimeIdentity().sessionExecutionId,
                                qs.writeIndex, qs.readIndex, backgroundI2c->sequence);
                }
            }
            continue;
        }

        if (stop) {
            diag::trace(diag::ConsumerTraceEvent::D6_LoopExit, 0, 0, 0, /*reason=*/1 /* stop */);
            break;
        }
        if (step == PollStep::DeferredFuture) {
            /* ABI 5 acrescentou um pedido sÃ­ncrono que pode ser publicado DEPOIS de termos
             * encontrado/agendado um evento normal futuro. Sem doorbell cross-process, encerrar
             * esta thread aqui deixa o mailbox sem consumidor enquanto o QEMU estÃ¡ bloqueado e
             * jÃ¡ nÃ£o consegue publicar outro heartbeat que acorde o Core. Continue observando a
             * arena; o callback futuro jÃ¡ estÃ¡ deduplicado por schedulePollAt(). O lock Ã© solto a
             * cada iteraÃ§Ã£o, entÃ£o o Scheduler pode executar o callback normalmente. */
            /* `yield()` sozinho causa starvation no Windows: esta thread readquire o mutex em um
             * laÃ§o quente antes de a worker conseguir executar o callback recÃ©m-agendado. A pausa
             * ocorre fora do mutex e limita a latÃªncia de descoberta do mailbox sem ocupar um
             * nÃºcleo nem impedir o Scheduler. */
            diag::trace(diag::ConsumerTraceEvent::D6_LoopExit, 0, 0, 0, /*reason=*/2 /* deferred-future wait */);
            waitForPollWork(state);
            continue;
        }
        if (step == PollStep::DispatchedReady) continue; // agrupa aÃ§Ãµes do mesmo timestamp.
        diag::trace(diag::ConsumerTraceEvent::D6_LoopExit, 0, 0, 0, /*reason=*/3 /* no-event wait */);
        waitForPollWork(state);
    }
    diag::trace(diag::ConsumerTraceEvent::ThreadStop, 0, 0, 0);
    if (restartAfterExit) {
        /*
         * Stop -> Run pode comeÃ§ar enquanto esta thread destacada jÃ¡ decidiu sair, mas antes de
         * publicar pollThreadRunning=false. Nesse intervalo startPolling() vÃª a flag antiga em
         * true e nÃ£o cria uma substituta; sem este handoff, a thread antiga sai logo depois e a
         * nova arena fica sem consumidor. Reavalie somente depois de baixar a flag. Se o novo Run
         * jÃ¡ estiver ativo, o CAS transfere a responsabilidade para uma Ãºnica nova thread; se ele
         * comeÃ§ar depois desta checagem, verÃ¡ a flag false e farÃ¡ a mesma coisa.
         */
        std::lock_guard<std::recursive_mutex> lock(state->mutex);
        state->pollThreadRunning.store(false, std::memory_order_release);
        McuComponent* self = state->owner;
        if (self && self->m_polling.load(std::memory_order_acquire) &&
            self->m_scheduler.isRunning() &&
            self->m_controller.arenaBridge().isOpen()) {
            self->startBackgroundPollThreadIfNeeded();
        }
        // Nada depois deste bloco pode voltar a agir como worker ativo.
    } else {
        state->pollThreadRunning.store(false, std::memory_order_release);
    }
}

// Corpo comum dos dois despertares de um mÃ³dulo (o normal e o rÃ­gido do TWAI), com o mutex do callback.
void McuComponent::runModuleWakeupLocked(size_t moduleIndex, std::vector<DeferredSchedulerCall>& schedulerCalls) {
    const uint64_t nowNs = m_scheduler.nowNs();
    // Antes do despertar: o SPI fecha nele o bloco, com a resposta que os escravos ja' deram a cada byte.
    advanceWiresLocked(nowNs, WireMoment::Event);
    m_modules[moduleIndex]->onWakeup(nowNs);
    if(m_checkedRuntime)m_checkedRuntime->noteModuleChange();
    if (m_modules[moduleIndex]->kind() == ModuleKind::Usart) forwardUartFramesLocked(&schedulerCalls);
    if (m_modules[moduleIndex]->kind() == ModuleKind::Spi) {
        collectSpiWireLocked(*m_modules[moduleIndex]);
        advanceWiresLocked(nowNs, WireMoment::Event);
    }
    if (m_controller.vnextBActive()) deliverGuestEventsLocked();
    if (m_controller.vnextBActive() && m_modules[moduleIndex]->kind() == ModuleKind::I2c) {
        // Pode iniciar a prÃ³xima transaÃ§Ã£o da fila: conta na mudanÃ§a elÃ©trica abaixo.
        completeVnextBElectricalI2cIfDoneLocked(m_modules[moduleIndex]->index());
    }
    const bool changed = refreshPinStatesLocked();
    // Este callback jÃ¡ roda com Scheduler::m_mutex liberado (ver
    // Scheduler::processNextEventLocked: unlock -> callback() -> lock) e na prÃ³pria
    // thread do Scheduler. Mesmo assim, chamadas que adquirem o lock do Scheduler
    // sÃ£o deferred atÃ© liberar o lock de lifetime do callback (ordem de locks).
    // Todos: a entrada de um pino isolado, entregue acima, pode ter acordado outro modulo.
    scheduleWakeupsForAllModules(nowNs, false, &schedulerCalls);
    if (!changed) publishVnextBGpioInputsLocked();
    // MudanÃ§a de FIFO/RX ou bit TX repetido nÃ£o altera o circuito elÃ©trico.
    if (changed) m_scheduler.markDirty(m_componentIndex);
    else m_scheduler.noteQuietEvent();
}

// Os temporizadores deste MCU no Scheduler, um por motivo de despertar: criados uma vez, so' mudam de prazo.
void McuComponent::createWakeups() {
    using Body = void (*)(McuComponent&, size_t, std::vector<DeferredSchedulerCall>&);
    const std::weak_ptr<CallbackState> weakState = m_callbackState;
    const auto make = [&](Body body, size_t argument) {
        return simulation::Scheduler::makeTimer([weakState, body, argument] {
            const std::shared_ptr<CallbackState> state = weakState.lock();
            if (!state) return;
            std::vector<DeferredSchedulerCall> schedulerCalls;
            {
                std::lock_guard<std::recursive_mutex> lock(state->mutex);
                if (state->owner) body(*state->owner, argument, schedulerCalls);
            }
            for (const DeferredSchedulerCall& call : schedulerCalls) call();
        });
    };
    m_pollWakeup.timer = make([](McuComponent& self, size_t, std::vector<DeferredSchedulerCall>& calls) {
        if (!self.take(self.m_pollWakeup)) return;
        if (!self.m_controller.vnextBActive()) {
            self.onPollEvent();
            return;
        }
        // Future VNEXT work is independent of legacy m_polling. Queue
        // any rearming until outside the lifetime lock: health readers
        // acquire Scheduler -> lifetime, so the opposite order deadlocks.
        self.pollAndDispatchPendingEvents(self.m_scheduler.nowNs(), &calls);
        // Sem mudanca num pino ligado ao circuito nao ha' o que resolver.
        if (self.m_changeAwaitingStamp) self.m_scheduler.markDirty(self.m_componentIndex);
        else self.m_scheduler.noteQuietEvent();
    }, 0);
    m_isolatedRefresh.timer = make([](McuComponent& self, size_t, std::vector<DeferredSchedulerCall>& calls) {
        if (!self.take(self.m_isolatedRefresh)) return;
        if (self.m_isolatedVoltageStale) calls.push_back({&self.m_scheduler, nullptr, 0, 0, {}, self.m_componentIndex});
        else self.m_scheduler.noteQuietEvent();
    }, 0);
    m_moduleWakeups.resize(m_modules.size());
    m_moduleHardWakeups.resize(m_modules.size());
    for (size_t i = 0; i < m_modules.size(); ++i) {
        m_moduleWakeups[i].timer = make([](McuComponent& self, size_t module, std::vector<DeferredSchedulerCall>& calls) {
            if (self.take(self.m_moduleWakeups[module])) self.runModuleWakeupLocked(module, calls);
        }, i);
        m_moduleHardWakeups[i].timer = make([](McuComponent& self, size_t module, std::vector<DeferredSchedulerCall>& calls) {
            if (self.take(self.m_moduleHardWakeups[module])) self.runModuleWakeupLocked(module, calls);
        }, i);
    }
}

bool McuComponent::take(Wakeup& wakeup) {
    if (wakeup.armedNs == QemuModule::kNoWakeup || wakeup.armedNs > m_scheduler.nowNs()) {
        m_scheduler.noteQuietEvent();
        return false;
    }
    wakeup.forget();
    return true;
}

uint64_t McuComponent::ownNextHardEventNs() const {
    uint64_t next = UINT64_MAX;
    const auto consider = [&next](const Wakeup& wakeup) {
        if (wakeup.hard && wakeup.armedNs != QemuModule::kNoWakeup) next = std::min(next, wakeup.armedNs);
    };
    consider(m_pollWakeup);
    consider(m_isolatedRefresh);
    for (const Wakeup& wakeup : m_moduleWakeups) consider(wakeup);
    for (const Wakeup& wakeup : m_moduleHardWakeups) consider(wakeup);
    return next;
}

void McuComponent::arm(Wakeup& wakeup, uint64_t dueNs, uint64_t atNs, simulation::LockstepSync sync,
                       bool schedulerLockHeld, std::vector<DeferredSchedulerCall>* deferred) {
    static_assert(QemuModule::kNoWakeup == simulation::Scheduler::kTimerOff);
    wakeup.dueNs = dueNs;
    wakeup.armedNs = atNs;
    wakeup.hard = sync == simulation::LockstepSync::Hard;
    const uint64_t version = ++m_wakeupVersion;
    // `deferred`: ver doc-comment de DeferredSchedulerCall no .hpp -- evita inversao de ordem de lock com
    // stamp() quando quem chama segura m_callbackState->mutex sem o do Scheduler.
    if (deferred) deferred->push_back({&m_scheduler, wakeup.timer, atNs, version, sync, 0});
    else if (schedulerLockHeld) m_scheduler.setTimerUnlocked(wakeup.timer, atNs, sync, version);
    else m_scheduler.setTimer(wakeup.timer, atNs, sync, version);
}

// TWAI: as bordas do proprio TX despertam o modulo como evento suave; o instante previsto da proxima
// interrupcao (fim de quadro, erro, recuperacao de bus off) vem num segundo despertar, rigido, que o
// adaptador da' em get_wakeups -- o guest para ali, nao em cada bit.
void McuComponent::scheduleModuleHardWakeup(size_t moduleIndex, uint64_t dueNs, uint64_t nowNs, bool schedulerLockHeld,
                                            std::vector<DeferredSchedulerCall>* deferred) {
    Wakeup& wakeup = m_moduleHardWakeups[moduleIndex];
    const uint64_t atNs = dueNs == QemuModule::kNoWakeup ? dueNs : std::max(dueNs, nowNs);
    if (atNs == wakeup.dueNs || (atNs != QemuModule::kNoWakeup && wakeup.dueNs <= atNs)) return;
    arm(wakeup, atNs, atNs, simulation::LockstepSync::Hard, schedulerLockHeld, deferred);
}

void McuComponent::scheduleModuleWakeup(size_t moduleIndex, uint64_t delayNs, uint64_t nowNs, bool schedulerLockHeld,
                                         std::vector<DeferredSchedulerCall>* deferred) {
    Wakeup& wakeup = m_moduleWakeups[moduleIndex];
    if (delayNs == QemuModule::kNoWakeup) {
        if (wakeup.dueNs != QemuModule::kNoWakeup)
            arm(wakeup, QemuModule::kNoWakeup, QemuModule::kNoWakeup, simulation::LockstepSync::Soft, schedulerLockHeld, deferred);
        return;
    }
    const uint64_t dueNs = nowNs + delayNs;
    if (wakeup.dueNs <= dueNs) return;
    // A USART so' mexe em saidas deste MCU enquanto transmite. Recebendo um quadro, o despertar entrega
    // um byte ao FIFO de RX do QEMU no fim do stop bit: e' uma entrada do guest, rigida como uma borda.
    const bool soft = lockstepSoftModule(m_modules[moduleIndex]->kind()) &&
                      !(m_modules[moduleIndex]->kind() == ModuleKind::Usart &&
                        m_modules[moduleIndex]->readRegister(m_modules[moduleIndex]->memStart() + LSDN_USART_CORE_RX_BUSY) != 0);
    // ABI 3.12: o de um modulo cujas saidas nao voltam ao firmware nao alcanca entrada nenhuma, nem com uma interrupcao armada
    const bool quiet = soft && moduleIndex < m_moduleQuiet.size() && m_moduleQuiet[moduleIndex] != 0;
    arm(wakeup, dueNs, deferred ? dueNs : m_scheduler.nowNs() + delayNs,
        quiet ? simulation::LockstepSync::Quiet : soft ? simulation::LockstepSync::Soft : simulation::LockstepSync::Hard,
        schedulerLockHeld, deferred);
}

void McuComponent::scheduleWakeupsForAllModules(uint64_t nowNs, bool schedulerLockHeld,
                                                 std::vector<DeferredSchedulerCall>* deferred) {
    // Os prazos deste mesmo instante ja' estao armados, e nenhum modulo mudou desde entao.
    const std::optional<uint64_t> epoch = m_adapter->stateEpoch();
    if (epoch && m_wakeupsEpoch == epoch && m_wakeupsNowNs == nowNs) {
        scheduleIsolatedRefresh(nowNs, schedulerLockHeld, deferred);
        return;
    }
    m_wakeupsEpoch = epoch;
    m_wakeupsNowNs = nowNs;
    if (!m_adapter->moduleWakeups(nowNs, m_wakeupDelayNs, m_wakeupHardDueNs)) {
        for (size_t i = 0; i < m_modules.size(); ++i) {
            m_wakeupDelayNs[i] = m_modules[i]->nextWakeupDelayNs(nowNs);
            m_wakeupHardDueNs[i] = QemuModule::kNoWakeup;
        }
    }
    m_moduleQuiet.resize(m_modules.size());
    if (!m_adapter->quietModules(m_moduleQuiet)) std::fill(m_moduleQuiet.begin(), m_moduleQuiet.end(), uint8_t{0});
    for (size_t i = 0; i < m_modules.size(); ++i) {
        if (m_wakeupHardDueNs[i] != QemuModule::kNoWakeup || m_moduleHardWakeups[i].dueNs != QemuModule::kNoWakeup)
            scheduleModuleHardWakeup(i, m_wakeupHardDueNs[i], nowNs, schedulerLockHeld, deferred);
        if (m_wakeupDelayNs[i] != QemuModule::kNoWakeup || m_moduleWakeups[i].dueNs != QemuModule::kNoWakeup)
            scheduleModuleWakeup(i, m_wakeupDelayNs[i], nowNs, schedulerLockHeld, deferred);
    }
    scheduleIsolatedRefresh(nowNs, schedulerLockHeld, deferred);
}

QemuModule* McuComponent::findModule(uint64_t address) const {
    if (m_lastFoundModule && m_lastFoundModule->owns(address)) return m_lastFoundModule; // rajadas no mesmo periferico
    for (const std::unique_ptr<QemuModule>& module : m_modules) {
        if (module->owns(address)) return m_lastFoundModule = module.get();
    }
    return nullptr;
}

namespace {
constexpr int kUsartMonitorDrainGuard = 1 << 20; // ver doc-comment de drainUsartMonitorHex no .hpp
constexpr char kHexDigits[] = "0123456789abcdef";
constexpr size_t kUartTapReceiverCap = 8192; // o mesmo limite do tap no adaptador (kUsartMonitorCap)
} // namespace

std::string McuComponent::drainUsartMonitorHex(uint64_t regionStart, bool tx) const {
    QemuModule* module = findModule(regionStart);
    if (!module) return {};
    // Achado 2026-09-29 (LasecPlot divergiu do monitor com o mesmo numero de bytes): o wakeup da
    // USART empurra no buffer do monitor segurando so' m_callbackState->mutex (o Scheduler solta o
    // seu antes do callback), e esta leitura via IPC segurava so' Scheduler::m_mutex -- push_back e
    // pop_front concorrentes no mesmo std::deque. Mesma regra de tryDrainUartTxWireTap(): nunca
    // esperar por este mutex com o do Scheduler tomado; ocupado = nada drenado, o proximo poll pega.
    std::unique_lock<std::recursive_mutex> lock(m_callbackState->mutex, std::try_to_lock);
    if (!lock.owns_lock()) return {};
    std::string hex;
    uint8_t byte = 0;
    module->beginMonitorDrain(tx);
    try {
        for (int guard = 0; guard < kUsartMonitorDrainGuard && module->drainMonitorByte(tx, byte); ++guard) {
            hex.push_back(kHexDigits[byte >> 4]);
            hex.push_back(kHexDigits[byte & 0x0Fu]);
        }
        module->endMonitorDrain(tx,true);
    } catch (...) { module->endMonitorDrain(tx,false);throw; }
    static const bool traceMonitor = [] {
        const char* value = std::getenv("LASECSIMUL_UART_MONITOR_TRACE");
        return value && std::strcmp(value, "1") == 0;
    }();
    if (traceMonitor) {
        // Sample under the same lock as the drain: this distinguishes missing
        // capture bytes from a guest/peripheral computation mismatch.
        std::fprintf(stderr, "[UART_MONITOR] region=%llu tx=%u dropped=%u bytes=%zu\n",
                     static_cast<unsigned long long>(regionStart), static_cast<unsigned>(tx),
                     module->monitorDroppedCount(tx), hex.size() / 2);
    }
    return hex;
}

// USART cujo TX sai agora pelo pino: o prÃ³prio mÃ³dulo no pino dedicado, ou a USART que o adaptador
// roteou para esta linha de GPIO (IO_MUX ou matriz). Com o mutex do callback tomado.
QemuModule* McuComponent::uartTxModuleOfPinLocked(size_t localPinIndex) const {
    const std::span<const PinMapping> mappings = m_adapter->pinMap();
    if (localPinIndex >= mappings.size() || localPinIndex >= m_moduleByPin.size()) return nullptr;
    const PinMapping& mapping = mappings[localPinIndex];
    QemuModule* module = m_moduleByPin[localPinIndex];
    if (!module) return nullptr;
    if (mapping.moduleKind == ModuleKind::Usart) return module->isOutputEnabled(mapping.bitOrLine) ? module : nullptr;
    const int32_t usart = module->uartTxOnLine(mapping.bitOrLine);
    if (usart < 0) return nullptr;
    for (const auto& candidate : m_modules) {
        if (candidate->kind() == ModuleKind::Usart && candidate->index() == static_cast<uint32_t>(usart)) {
            return candidate.get();
        }
    }
    return nullptr;
}

bool McuComponent::pinHasUartTxWireTap(size_t localPinIndex) const {
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    QemuModule* usart = uartTxModuleOfPinLocked(localPinIndex);
    return usart && usart->hasWireTap();
}

void McuComponent::setSpiBytePairs(std::vector<uint32_t> clockPins, std::vector<uint32_t> dataPins,
                                   std::vector<uint32_t> misoPins) {
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    m_adapter->setSpiBytePairsWithMiso(clockPins, dataPins, misoPins);
}

void McuComponent::collectSpiWireLocked(QemuModule& module) {
    // O SPI, e (ABI 3.9) qualquer modulo que anuncie pedacos sem bordas: o I2S com alguem olhando os pinos.
    if (module.kind() != ModuleKind::Spi && !module.announcesSpiBytes()) return;
    auto source = std::find_if(m_spiWires.begin(), m_spiWires.end(),
                               [&](const SpiWireSource& candidate) { return candidate.module == &module; });
    if (source == m_spiWires.end()) source = m_spiWires.insert(m_spiWires.end(), SpiWireSource{&module, {}});
    std::vector<LsdnSpiWireByte>& bytes = source->wire.bytes;
    if (module.announcesSpiBytes()) {
        for (;;) {
            constexpr size_t kChunk = 64;
            const size_t before = bytes.size();
            bytes.resize(before + kChunk);
            const size_t count = module.drainSpiBytes(std::span<LsdnSpiWireByte>(bytes).subspan(before));
            bytes.resize(before + count);
            if (count < kChunk) break;
        }
    } else {
        // Adaptador anterior ao 3.7: um byte por vez, no instante em que o escravo o fecharia.
        LsdnSpiWireByte byte{m_scheduler.nowNs(), 0, 0, 0, 0, 0, 8, 0, 0};
        for (int guard = 0; guard < 64 && module.drainSpiByte(byte.byte, byte.clock_pin, byte.data_pin); ++guard) bytes.push_back(byte);
    }
    if (!bytes.empty()) m_wireActive.store(true, std::memory_order_release);
}

void McuComponent::advanceWiresLocked(uint64_t untilNs, WireMoment moment) {
    if (!m_wireActive.load(std::memory_order_relaxed)) return;
    bool active = false;
    for (SpiWireSource& source : m_spiWires) {
        if (source.wire.bytes.empty() && !source.wire.shown) continue;
        if (!m_spiWireHandler) {
            source.wire = {};
            continue;
        }
        m_spiMisoReplies.clear();
        m_spiWireHandler(m_componentIndex, source.wire, untilNs, moment, m_spiMisoReplies);
        for (const auto& [seq, byte] : m_spiMisoReplies)
            source.module->writeRegisterAt(source.module->memStart() + LSDN_SPI_CORE_MISO_BYTE,
                                           (static_cast<uint64_t>(seq) << 32) | byte, untilNs);
        active = active || source.wire.shown || !source.wire.bytes.empty();
    }
    for (McuI2cWire& wire : m_i2cWires) {
        if (wire.idle()) continue;
        if (!m_i2cWireHandler) wire = {};
        else if (moment == WireMoment::AcceptedStep) m_i2cWireHandler(m_componentIndex, wire, untilNs);
        active = active || !wire.idle();
    }
    m_wireActive.store(active, std::memory_order_release);
}

void McuComponent::cutWiresLocked(bool everything) {
    for (SpiWireSource& source : m_spiWires) source.wire.cut(everything ? 0 : source.wire.delivered);
    for (McuI2cWire& wire : m_i2cWires) wire.cut(everything ? 0 : m_scheduler.nowNs());
}

void McuComponent::setPinConnected(size_t localPinIndex, bool connected) {
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    if (m_pinConnected.size() < m_pins.size()) m_pinConnected.resize(m_pins.size(), 1);
    if (localPinIndex < m_pinConnected.size()) m_pinConnected[localPinIndex] = connected ? 1 : 0;
    m_feedAllPins = true;
}

void McuComponent::setPinTransitionsObserved(size_t localPinIndex, PinObservation observation) {
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    if (localPinIndex < m_adapter->pinMap().size()) {
        m_adapter->setPinTransitionsObserved(static_cast<uint32_t>(localPinIndex), observation);
        m_guestInputsFresh = false; // o snapshot pode dizer ao QEMU quem olha os pinos (o I2S, ABI 3.9)
    }
}

void McuComponent::setPinSteady(size_t localPinIndex, bool steady) {
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    if (localPinIndex >= m_adapter->pinMap().size()) return;
    m_adapter->setPinSteady(static_cast<uint32_t>(localPinIndex), steady);
    m_guestInputsFresh = false; // o snapshot diz ao QEMU o que um mestre SPI vai ler
}

void McuComponent::setPinFeedsBack(size_t localPinIndex, int32_t feedsBack) {
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    if (localPinIndex >= m_adapter->pinMap().size()) return;
    m_adapter->setPinFeedsBack(static_cast<uint32_t>(localPinIndex), feedsBack);
    m_guestInputsFresh = false; // o snapshot diz ao QEMU quais saidas nao voltam (ABI 3.12)
}

void McuComponent::setPinPeerReachable(size_t localPinIndex, bool reachable) {
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    if (localPinIndex >= m_adapter->pinMap().size()) return;
    m_adapter->setPinPeerReachable(static_cast<uint32_t>(localPinIndex), reachable);
    m_peerLookaheadEpoch.reset();
}

void McuComponent::setPinUartLink(size_t localPinIndex, std::vector<std::pair<McuComponent*, uint32_t>> receivers) {
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    if (localPinIndex >= m_adapter->pinMap().size()) return;
    m_adapter->setPinUartLink(static_cast<uint32_t>(localPinIndex), !receivers.empty());
    if (receivers.empty()) m_uartLinks.erase(static_cast<uint32_t>(localPinIndex));
    else m_uartLinks[static_cast<uint32_t>(localPinIndex)] = std::move(receivers);
}

void McuComponent::forwardUartFramesLocked(std::vector<DeferredSchedulerCall>* deferred) {
    if (m_uartLinks.empty()) return;
    std::array<LsdnUartFrame, 16> frames{};
    for (size_t count = frames.size(); count == frames.size();) {
        count = m_adapter->drainUartFrames(frames);
        for (const LsdnUartFrame& frame : std::span(frames).first(count)) {
            const auto it = m_uartLinks.find(frame.pin);
            if (it == m_uartLinks.end()) continue;
            for (const auto& [receiver, pin] : it->second) {
                LsdnUartFrame arriving = frame;
                arriving.pin = pin;
                receiver->acceptUartFrame(arriving, deferred);
            }
        }
    }
}

/* Chega antes da borda do start: o transmissor diz o quadro no instante em que o comeca, antes de o circuito levar o nivel ao
 * pino deste. Os despertares que a borda arma ja' sabem do quadro; os de agora mudam so' se ele ja' tinha chegado. */
bool McuComponent::acceptUartFrame(const LsdnUartFrame& frame, std::vector<DeferredSchedulerCall>* deferred) {
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    if (!m_controller.vnextBActive() || m_controller.vnextBAttachment().artifactMinor() < 7) return false;
    if (frame.pin >= m_adapter->pinMap().size() || !m_adapter->acceptUartFrame(frame)) return false;
    m_uartFramesAccepted.fetch_add(1, std::memory_order_relaxed);
    m_guestInputsFresh = false; // o byte sai na proxima publicacao das entradas, antes do horizonte
    if (deferred) scheduleWakeupsForAllModules(m_scheduler.nowNs(), false, deferred);
    return true;
}

void McuComponent::setUartTapReceivers(const std::vector<std::pair<uint32_t, size_t>>& receiverPins) {
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    m_uartTapReceivers.clear();
    for (const auto& [component, pin] : receiverPins) {
        auto it = std::find_if(m_uartTapReceivers.begin(), m_uartTapReceivers.end(),
                               [component = component](const UartTapReceiver& r) { return r.component == component; });
        if (it == m_uartTapReceivers.end()) it = m_uartTapReceivers.insert(m_uartTapReceivers.end(), UartTapReceiver{component, {}, {}});
        it->pins.push_back(pin);
    }
}

std::optional<std::string>
McuComponent::tryDrainUartTxWireTap(size_t localPinIndex, uint32_t receiver, bool& busy) const {
    busy = false;
    const std::span<const PinMapping> mappings = m_adapter->pinMap();
    if (localPinIndex >= mappings.size() || localPinIndex >= m_moduleByPin.size()) return std::nullopt;
    const ModuleKind kind = mappings[localPinIndex].moduleKind;
    if (kind != ModuleKind::Usart && kind != ModuleKind::Gpio) return std::nullopt;

    // tryDrainUartRx() chama isto com Scheduler::m_mutex tomado. NUNCA espere aqui pelo mutex do
    // callback: um wakeup UART pode estar segurando-o e prestes a marcar o Scheduler dirty, ordem
    // inversa que deadlockaria os dois. Se a UART estiver atualizando neste exato instante,
    // identifique o pino como fonte (string vazia) e deixe o poll do instrumento tentar de novo;
    // principalmente, nao caia no decoder eletrico e nao consuma seu buffer nessa tentativa.
    std::unique_lock<std::recursive_mutex> lock(m_callbackState->mutex, std::try_to_lock);
    if (!lock.owns_lock()) {
        busy = true;
        return std::nullopt;
    }

    QemuModule* module = uartTxModuleOfPinLocked(localPinIndex);
    if (!module) return std::nullopt;

    // No chip dois receptores no mesmo TX veem os mesmos bytes (o GPIO1 e o UART0_TX sÃ£o o mesmo
    // U0TXD): o tap do adaptador Ã© drenado uma vez e cada byte vai para a fila de todo receptor cujo
    // pino carrega agora este TX -- uma vez por receptor, mesmo com dois pinos dele no mesmo TX.
    auto self = std::find_if(m_uartTapReceivers.begin(), m_uartTapReceivers.end(),
                             [receiver](const UartTapReceiver& r) { return r.component == receiver; });
    if (self == m_uartTapReceivers.end()) self = m_uartTapReceivers.insert(m_uartTapReceivers.end(), UartTapReceiver{receiver, {}, {}});
    if (std::find(self->pins.begin(), self->pins.end(), localPinIndex) == self->pins.end()) self->pins.push_back(localPinIndex);
    std::vector<UartTapReceiver*> targets;
    for (UartTapReceiver& r : m_uartTapReceivers) {
        if (std::any_of(r.pins.begin(), r.pins.end(), [&](size_t pin) { return uartTxModuleOfPinLocked(pin) == module; })) {
            targets.push_back(&r);
        }
    }
    uint8_t byte = 0;
    for (int guard = 0; guard < kUsartMonitorDrainGuard && module->drainWireTapByte(byte); ++guard) {
        for (UartTapReceiver* target : targets) {
            if (target->pending.size() >= kUartTapReceiverCap) target->pending.pop_front();
            target->pending.push_back(byte);
        }
    }
    std::string hex;
    hex.reserve(self->pending.size() * 2);
    for (const uint8_t b : self->pending) {
        hex.push_back(kHexDigits[b >> 4]);
        hex.push_back(kHexDigits[b & 0x0Fu]);
    }
    self->pending.clear();
    return hex;
}

namespace {
int hexNibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
} // namespace

void McuComponent::injectUsartRxHex(uint64_t regionStart, const std::string& hex) {
    QemuModule* module = findModule(regionStart);
    if (!module) return;
    std::vector<uint8_t> bytes;
    bytes.reserve(hex.size() / 2);
    for (size_t i = 0; i + 1 < hex.size(); i += 2) {
        const int hi = hexNibble(hex[i]);
        const int lo = hexNibble(hex[i + 1]);
        if (hi < 0 || lo < 0) break;
        bytes.push_back(static_cast<uint8_t>((hi << 4) | lo));
    }
    if (bytes.empty()) return;
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    module->injectRxBytes(bytes.data(), bytes.size());
    m_guestInputsFresh = false;
    if (!m_controller.vnextBActive()) return;
    // O adaptador de um chip sem FIFO entrega os bytes no tempo da linha, a partir do despertar do modulo. Uma propriedade
    // chega pela fila de comandos do Scheduler, com o mutex dele.
    scheduleWakeupsForAllModules(m_scheduler.nowNsUnlocked(), true);
    deliverGuestEventsLocked();
    // Fora do ciclo do Scheduler (caixa de envio do monitor): toca a campainha jÃ¡.
    m_controller.vnextBAttachment().flushSignal();
}

bool McuComponent::deliverGuestEventsLocked() {
    // Com o anel cheio o que falta fica no adaptador ate' a proxima publicacao das entradas, que nao conta como em
    // dia enquanto sobrar algo. Quem decide e' o que saiu daqui, nao o anel: o QEMU pode esvazia-lo logo depois.
    auto& attachment = m_controller.vnextBAttachment();
    for (; !m_coreGuestEvents.empty(); m_coreGuestEvents.pop_front())
        if (!attachment.publishRegisterResult(m_coreGuestEvents.front().address, m_coreGuestEvents.front().value)) {
            m_guestInputsFresh = false;
            return false;
        }
    std::array<LsdnGuestEvent, 64> events;
    for (uint32_t room = attachment.c2aFree(); room != 0; room = attachment.c2aFree()) {
        const size_t cap = std::min<size_t>(room, events.size());
        const size_t count = m_adapter->drainGuestEvents(std::span(events).first(cap));
        for (const LsdnGuestEvent& event : std::span(events).first(count)) {
            if (event.kind == LSDN_GUEST_EVENT_UART_RX)
                attachment.publishUartRxByte(static_cast<uint32_t>(event.address), static_cast<uint8_t>(event.value),
                                             static_cast<uint8_t>((event.value >> 8) & 15u));
            else if (event.kind == LSDN_GUEST_EVENT_UART_RX_AT) {
                // A hora no relogio do guest; uma que ja' passou chega na hora em que ele a recebe.
                const uint64_t originNs = m_qemuTimeOriginNs.load(std::memory_order_relaxed);
                attachment.publishUartRxByteAt(static_cast<uint32_t>((event.value >> 32) & 0xFFu), static_cast<uint8_t>(event.value),
                                               static_cast<uint8_t>((event.value >> 8) & 15u), event.address - std::min(event.address, originNs));
            } else attachment.publishRegisterResult(event.address, event.value);
        }
        if (count < cap) return true;
    }
    m_guestInputsFresh = false;
    return false;
}

QemuModule* McuComponent::moduleOf(ModuleKind kind, uint32_t index) const {
    for (const std::unique_ptr<QemuModule>& module : m_modules)
        if (module->kind() == kind && module->index() == index) return module.get();
    return nullptr;
}

std::vector<PropertyDescriptor> McuComponent::propertyDescriptors() {
    std::vector<PropertyDescriptor> descriptors;
    for (const MemoryRegion& region : m_adapter->memoryRegions()) {
        if (region.moduleKind != ModuleKind::Usart) continue;
        const uint64_t regionStart = region.start;
        for (const bool tx : {true, false}) {
            PropertyDescriptor descriptor;
            descriptor.name = "uart" + std::to_string(region.moduleIndex) + (tx ? "_tx_monitor_hex" : "_rx_monitor_hex");
            descriptor.get = [this, regionStart, tx]() -> PropertyValue { return drainUsartMonitorHex(regionStart, tx); };
            descriptor.set = [](const PropertyValue&) {}; // somente leitura -- `set` nunca chamado pelo caminho previsto
            descriptor.schema.id = descriptor.name;
            descriptor.schema.valueKind = PropertyValueKind::String;
            descriptor.schema.flags = PropertySchemaHidden | PropertySchemaReadOnly;
            descriptors.push_back(std::move(descriptor));
            PropertyDescriptor dropped;
            dropped.name="uart"+std::to_string(region.moduleIndex)+(tx?"_tx_monitor_dropped_count":"_rx_monitor_dropped_count");
            auto last=std::make_shared<std::atomic<uint32_t>>(0);
            dropped.get=[this,regionStart,tx,last]() -> PropertyValue {
                std::unique_lock<std::recursive_mutex> lock(m_callbackState->mutex,std::try_to_lock);
                if(lock.owns_lock())if(auto* module=findModule(regionStart))last->store(module->monitorDroppedCount(tx),std::memory_order_relaxed);
                return double(last->load(std::memory_order_relaxed));
            };
            dropped.set=[](const PropertyValue&){};dropped.schema.id=dropped.name;
            dropped.schema.valueKind=PropertyValueKind::Number;dropped.schema.flags=PropertySchemaHidden|PropertySchemaReadOnly;
            descriptors.push_back(std::move(dropped));
        }
        // Lado ESCRITA do monitor (mcu_abi.h minor 7) -- caixa de envio do "Abrir monitor serial"
        // injeta hex aqui, que vira bytes reais no RX desta USART via injectUsartRxHex/
        // QemuModule::injectRxBytes. `get` nunca Ã© lido pelo caminho previsto (write-only de
        // verdade, ao contrÃ¡rio dos dois acima que sÃ£o somente-leitura).
        {
            PropertyDescriptor descriptor;
            descriptor.name = "uart" + std::to_string(region.moduleIndex) + "_rx_inject_hex";
            descriptor.get = []() -> PropertyValue { return std::string{}; };
            descriptor.set = [this, regionStart](const PropertyValue& value) {
                if (const auto* hex = std::get_if<std::string>(&value)) injectUsartRxHex(regionStart, *hex);
            };
            descriptor.schema.id = descriptor.name;
            descriptor.schema.valueKind = PropertyValueKind::String;
            descriptor.schema.flags = PropertySchemaHidden;
            descriptors.push_back(std::move(descriptor));
        }
    }
    return descriptors;
}

bool McuComponent::pinIsolatedLocked(size_t pin) const {
    return m_pinConnected.size() == m_pins.size() && !m_pinConnected[pin];
}

double McuComponent::isolatedPinVoltsLocked(size_t pin) const {
    const uint8_t state = m_pinStates[pin];
    if ((state & QemuModule::kPinAnalog) != 0) return m_pinAnalog[pin].volts;
    if ((state & QemuModule::kPinOutputEnabled) != 0) return (state & QemuModule::kPinOutputHigh) != 0 ? kDriveHighVolts : 0.0;
    const bool up = (state & QemuModule::kPinPullUp) != 0, down = (state & QemuModule::kPinPullDown) != 0;
    return up ? (down ? kDriveHighVolts / 2.0 : kDriveHighVolts) : 0.0;
}

// Le o estado eletrico de todos os pinos (uma chamada por modulo) e o compara com o da ultima leitura: e' a
// unica pergunta feita depois de mexer num modulo. Devolve true quando um pino ligado ao circuito mudou (o
// circuito tem de ser resolvido). Um pino sem nada no no' nao precisa do solver: a tensao dele e' a que o
// proprio chip impoe e volta ao modulo aqui mesmo; a do no', para a tela, sai do proximo stamp
// (scheduleIsolatedRefresh).
bool McuComponent::refreshPinStatesLocked() {
    // Nada tocou o adaptador desde a ultima leitura: os pinos e as entradas sao os mesmos. Uma borda passa por aqui no
    // despertar do modulo, no stamp e depois do solve.
    const std::optional<uint64_t> epoch = m_adapter->stateEpoch();
    if (epoch && m_pinStatesEpoch == epoch) return false;
    m_pinStatesEpoch.reset();
    m_guestInputsFresh = false;
    bool observed = false;
    // A entrada de um pino isolado pode mudar uma saida (falha do MCPWM): le de novo depois de entrega-la.
    for (int pass = 0; pass < 4; ++pass) {
        bool fed = false;
        for (PinBatch& batch : m_pinBatches) {
            batch.module->pinStates(batch.bitsOrLines, batch.freshStates);
            // O caso de quase toda chamada: nada mudou desde a ultima leitura.
            if (!batch.hasAnalog && batch.freshStates == batch.seenStates) continue;
            batch.seenStates = batch.freshStates;
            batch.hasAnalog = false;
            for (size_t i = 0; i < batch.pinIndices.size(); ++i) {
                const uint32_t pin = batch.pinIndices[i];
                const uint8_t state = electricalPinState(batch.freshStates[i]);
                bool changed = state != m_pinStates[pin];
                if ((state & QemuModule::kPinAnalog) != 0) {
                    batch.hasAnalog = true;
                    // Uma fonte analogica muda de valor sem mudar o estado (o DAC, a medicao de toque).
                    PinAnalog source;
                    if (!batch.module->pinAnalog(batch.bitsOrLines[i], source.volts, source.ohms)) source = {};
                    changed = changed || source.volts != m_pinAnalog[pin].volts || source.ohms != m_pinAnalog[pin].ohms;
                    m_pinAnalog[pin] = source;
                }
                if (!changed) continue;
                m_pinStates[pin] = state;
                if (!pinIsolatedLocked(pin)) {
                    observed = true;
                    continue;
                }
                m_isolatedVoltageStale = true;
                if (batch.module->kind() == ModuleKind::Usart) continue; // ver stamp()
                batch.inputBits.push_back(batch.bitsOrLines[i]);
                batch.inputVoltages.push_back(isolatedPinVoltsLocked(pin));
            }
            fed = feedPinVoltagesLocked(batch) || fed;
        }
        if (!fed) {
            m_pinStatesEpoch = m_adapter->stateEpoch();
            break;
        }
    }
    return observed;
}

bool McuComponent::feedPinVoltagesLocked(PinBatch& batch) {
    if (batch.inputBits.empty()) return false;
    batch.module->setInputVoltagesAt(batch.inputBits, batch.inputVoltages, m_scheduler.nowNsUnlocked());
    if(m_checkedRuntime)m_checkedRuntime->noteInputVoltages(batch.module,batch.inputBits,batch.inputVoltages);
    batch.inputBits.clear();
    batch.inputVoltages.clear();
    m_guestInputsFresh = false;
    return true;
}

bool McuComponent::applyNodeVoltages(std::span<const McuPinVoltage> voltages) {
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    bool fed = false;
    for (const McuPinVoltage& v : voltages) {
        if (v.pin >= m_pinBatchByPin.size() || m_pinBatchByPin[v.pin] == kNoPinBatch || pinIsolatedLocked(v.pin)) continue;
        PinBatch& batch = m_pinBatches[m_pinBatchByPin[v.pin]];
        if ((m_pinStates[v.pin] & QemuModule::kPinOutputEnabled) == 0) {
            m_inputVolts.resize(m_pinStates.size(), 0.0);
            m_stepVoltageChange = std::max(m_stepVoltageChange, std::abs(v.volts - m_inputVolts[v.pin]));
            m_inputVolts[v.pin] = v.volts;
        }
        batch.inputBits.push_back(m_adapter->pinMap()[v.pin].bitOrLine);
        batch.inputVoltages.push_back(v.volts);
    }
    for (PinBatch& batch : m_pinBatches) fed = feedPinVoltagesLocked(batch) || fed;
    if (!fed) return false;
    const bool observed = refreshPinStatesLocked();
    publishVnextBGpioInputsLocked();
    scheduleWakeupsForAllModules(m_scheduler.nowNsUnlocked(), true);
    return observed;
}

void McuComponent::noteAnalogStep(uint64_t previousNs, uint64_t nowNs, bool settled) {
    constexpr double kReadingVolts = 1e-4;         // a resolução do que o guest lê (0,1 mV)
    constexpr uint64_t kLongestNs = 100'000;       // uma inclinação nula agora não promete nada além de um passo
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    const double change = std::exchange(m_stepVoltageChange, 0.0);
    if (nowNs == 0) m_analogHoldsUntilNs = UINT64_MAX;
    else if (!settled || nowNs <= previousNs) m_analogHoldsUntilNs = nowNs; // a inclinação depois do evento ainda não se viu
    else {
        const double holdsNs = change > 0.0 ? kReadingVolts * static_cast<double>(nowNs - previousNs) / change : static_cast<double>(kLongestNs);
        m_analogHoldsUntilNs = nowNs + static_cast<uint64_t>(std::min(holdsNs, static_cast<double>(kLongestNs)));
    }
}

// A tensao do no' de um pino isolado so' interessa a tela (a cor do fio, o valor no cursor): resolver o
// circuito algumas dezenas de vezes por segundo basta, seja qual for a frequencia do sinal.
void McuComponent::scheduleIsolatedRefresh(uint64_t nowNs, bool schedulerLockHeld, std::vector<DeferredSchedulerCall>* deferred) {
    constexpr uint64_t kRefreshNs = 20'000'000;
    if (!m_isolatedVoltageStale) return;
    // Agendado e ainda por vir (um reset do Scheduler descarta o evento e volta o relogio).
    if (m_isolatedRefresh.dueNs != QemuModule::kNoWakeup && m_isolatedRefresh.dueNs > nowNs &&
        m_isolatedRefresh.dueNs - nowNs <= kRefreshNs) return;
    const uint64_t dueNs = nowNs + kRefreshNs;
    arm(m_isolatedRefresh, dueNs, deferred ? dueNs : m_scheduler.nowNs() + kRefreshNs, simulation::LockstepSync::Soft,
        schedulerLockHeld, deferred);
}

void McuComponent::publishVnextBGpioInputsLocked() {
    if (!m_controller.vnextBActive() || m_guestInputsFresh) return;
    std::array<uint64_t, LSDN_GUEST_SNAPSHOT_WORDS> words{};
    const std::optional<uint32_t> flags = m_adapter->guestInputs(m_scheduler.nowNsUnlocked(), words);
    if (!flags) {
        if (!std::exchange(m_guestInputsMissingReported, true))
            std::fprintf(stderr, "[LasecSimul] adaptador de MCU sem get_guest_inputs (mcu_abi.h 3.7): o firmware nao ve as entradas\n");
        return;
    }
    m_guestInputFlags = *flags;
    const auto pending = [&](uint32_t bit) { return (*flags & bit) != 0; };
    qemu::VnextBAttachment& attachment = m_controller.vnextBAttachment();
    if (!m_vnextBGpioInPublished || words != m_vnextBPublishedGpioIn) {
        if (attachment.publishSnapshot(reinterpret_cast<const uint8_t*>(words.data()), sizeof(words))) {
            m_vnextBPublishedGpioIn = words;
            m_vnextBGpioInPublished = true;
        }
    }
    bool delivered = m_vnextBGpioInPublished && words == m_vnextBPublishedGpioIn;
    // The snapshot only serves the guest's own GPIO_IN reads. The real chip also latches an edge
    // interrupt the moment the pad changes, so each changed word is pushed to QEMU's GPIO model
    // as well. A full C2A ring is retried on the next call.
    for (size_t i = 0; i < m_guestInterface.pushed_word_count; ++i) {
        if (m_vnextBNotifiedGpioInValid[i] && m_vnextBNotifiedGpioIn[i] == words[i]) continue;
        if (!attachment.publishRegisterResult(m_guestInterface.pushed_word_address[i], words[i])) {
            delivered = false;
            continue;
        }
        m_vnextBNotifiedGpioIn[i] = words[i];
        m_vnextBNotifiedGpioInValid[i] = true;
    }
    // O que os modulos tem para o guest: bytes recebidos, itens do RMT, eventos do PCNT, do MCPWM, do TWAI, do I2C
    // escravo, as amostras do ADC pelo I2S. Depois do ultimo byte de uma mensagem a UART nao tem outro despertar:
    // com o anel cheio, sem isto ele so' chegava ao firmware com a mensagem seguinte.
    if ((pending(LSDN_GUEST_PENDING_MASK) || !m_coreGuestEvents.empty()) && !deliverGuestEventsLocked()) delivered = false;
    // Nada a repetir ate' o proximo evento: o que o guest le esta' publicado, so' o tempo nao o muda e o anel
    // coube tudo.
    m_guestInputsFresh = delivered && !pending(LSDN_GUEST_TIME_VARYING);
}

void McuComponent::setI2cAcceptance(uint32_t bus, uint64_t word) {
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    if (bus >= m_i2cAcceptance.size() || m_i2cAcceptance[bus] == word || !m_controller.vnextBActive()) return;
    m_i2cAcceptance[bus] = word;
    m_i2cEarly.store(std::any_of(m_i2cAcceptance.begin(), m_i2cAcceptance.end(),
                                 [](uint64_t accepted) { return (accepted & LASEC_AT_I2C_EARLY) != 0; }),
                     std::memory_order_relaxed);
    m_controller.vnextBAttachment().setI2cAcceptance(bus, word);
}

void McuComponent::replyToI2cByEventLocked(uint32_t bus, uint64_t value) {
    const QemuModule* module = moduleOf(ModuleKind::I2c, bus);
    if (!module) return;
    m_coreGuestEvents.push_back({module->memStart() + LSDN_I2C_CORE_REPLY, value, LSDN_GUEST_EVENT_REGISTER, 0});
    m_vnextI2cCompletionCount.fetch_add(1, std::memory_order_relaxed);
    deliverGuestEventsLocked();
}

void McuComponent::startOrQueueVnextBElectricalI2cLocked(uint32_t lane, uint64_t requestSeq,
                                                         std::vector<uint8_t> op, uint64_t nowNs) {
    const uint32_t bus = op[0] & 15u;
    VnextBI2cBus& wires = m_vnextBI2c[bus];
    wires.queued.push_back(VnextBElectricalI2c{lane, requestSeq, std::move(op)});
    // A em curso pode ter sido abandonada (o periférico desligado ou resetado): o motor parou sem um fim dela.
    if (!wires.current) startVnextBElectricalI2cLocked(bus, nowNs);
    // Transação sem nada para pôr no fio (continuação só com o endereço de roteamento) não gera
    // wakeup do motor: conclui já.
    completeVnextBElectricalI2cIfDoneLocked(bus);
}

void McuComponent::startVnextBElectricalI2cLocked(uint32_t bus, uint64_t nowNs) {
    VnextBI2cBus& wires = m_vnextBI2c[bus];
    while (!wires.current && !wires.queued.empty()) {
        VnextBElectricalI2c transaction = std::move(wires.queued.front());
        wires.queued.pop_front();
        // O envelope: ver LASEC_AT_I2C_* em artifact_transport_abi.h.
        const std::vector<uint8_t>& op = transaction.op;
        uint16_t txBytes = 0, rxBytes = 0;
        uint64_t periodNs = 0;
        std::memcpy(&txBytes, op.data() + 2, sizeof(txBytes));
        std::memcpy(&rxBytes, op.data() + 4, sizeof(rxBytes));
        std::memcpy(&periodNs, op.data() + 6, sizeof(periodNs));
        transaction.start = (op[1] & LASEC_AT_I2C_START) != 0;
        transaction.replyByEvent = (op[1] & LASEC_AT_I2C_EVENT) != 0;
        transaction.posted = (op[1] & LASEC_AT_I2C_POSTED) != 0;
        transaction.tag = op[0] >> 4;
        const bool stop = (op[1] & LASEC_AT_I2C_WIRE_STOP) != 0;
        const bool lastReadNack = (op[1] & LASEC_AT_I2C_LAST_NACK) != 0;
        QemuModule* module = moduleOf(ModuleKind::I2c, bus);
        if (!module) {
            I2cTransferResult nack{};
            nack.handled = true;
            nack.firstNack = 0;
            m_controller.vnextBAttachment().respondToI2c(transaction.lane, transaction.requestSeq, nack, {});
            continue;
        }
        // Com resposta por evento quem decide o que vem depois de um NACK é o guest, e todo passo conta.
        const uint32_t eachReports = transaction.replyByEvent ? LSDN_I2C_OP_REPORT : 0u;
        const auto queue = [&](uint32_t kind, uint8_t byte, uint32_t flags) {
            module->writeRegisterAt(module->memStart() + LSDN_I2C_CORE_OP, byte | (kind << 8) | flags | eachReports, nowNs);
            ++transaction.results;
        };
        const uint32_t abortOnNack = transaction.replyByEvent ? 0u : LSDN_I2C_OP_ABORT;
        if (periodNs > 0) module->writeRegisterAt(module->memStart() + LSDN_I2C_CORE_PERIOD, periodNs, nowNs);
        const uint8_t* tx = op.data() + 14;
        if (transaction.start) {
            if ((op[1] & LASEC_AT_I2C_SPLIT) == 0) queue(LSDN_I2C_OP_RESTART, 0, 0);
            if (txBytes) queue(LSDN_I2C_OP_WRITE, tx[0], abortOnNack);
        }
        for (uint16_t i = 1; i < txBytes; ++i) queue(LSDN_I2C_OP_WRITE, tx[i], abortOnNack);
        // O mestre confirma cada byte lido; o último leva o ACK_VAL do último READ da lista (ESP-IDF:
        // READ n-1 com ACK + READ 1 com NACK antes do STOP).
        for (uint16_t i = 0; i < rxBytes; ++i) queue(LSDN_I2C_OP_READ, 0, lastReadNack && i + 1 == rxBytes ? LSDN_I2C_OP_NACK : 0u);
        if (stop) queue(LSDN_I2C_OP_STOP, 0, 0);
        wires.current = std::move(transaction);
    }
}

void McuComponent::completeVnextBElectricalI2cIfDoneLocked(uint32_t bus) {
    if (bus >= m_vnextBI2c.size() || !m_vnextBI2c[bus].current) return;
    VnextBI2cBus& wires = m_vnextBI2c[bus];
    const VnextBElectricalI2c& transaction = *wires.current;
    QemuModule* module = moduleOf(ModuleKind::I2c, bus);
    if (!module) return;
    const uint64_t base = module->memStart();
    const uint64_t results = module->readRegister(base + LSDN_I2C_CORE_RESULT_COUNT);
    const bool idle = module->readRegister(base + LSDN_I2C_CORE_BUSY) == 0;
    // O guest que move o barramento byte a byte vê o fim de cada um quando SCL desce, não quando o motor se acalma.
    if (!idle && (!transaction.replyByEvent || results < transaction.results)) return;

    I2cTransferResult result{};
    result.handled = true;
    result.firstNack = UINT32_MAX;
    result.addressAck = !transaction.start; // continuação: o alvo já foi selecionado antes
    std::array<uint8_t, 32> rx{};
    uint32_t rxCount = 0;
    uint32_t writes = 0;
    uint64_t last = 0;
    bool allAcked = true;
    for (uint64_t i = 0; i < results; ++i) {
        const uint64_t word = last = module->readRegister(base + LSDN_I2C_CORE_RESULT);
        const bool ack = (word & (1u << 8)) != 0;
        allAcked = allAcked && ack;
        if (((word >> 9) & 0x3u) == LSDN_I2C_OP_WRITE) {
            if (transaction.start && writes == 0) {
                result.addressAck = ack;
            } else if (!ack && result.firstNack == UINT32_MAX) {
                result.firstNack = writes - (transaction.start ? 1u : 0u);
            }
            ++writes;
        } else if (rxCount < rx.size()) {
            rx[rxCount++] = static_cast<uint8_t>(word & 0xFFu);
        }
    }
    result.rxSize = rxCount;
    if (transaction.replyByEvent && !transaction.posted) {
        replyToI2cByEventLocked(bus, (transaction.tag << 12) | (last & (0xFFu | LSDN_I2C_RESULT_LOST)) | (allAcked && results ? 1u << 8 : 0u) | LSDN_I2C_REPLY_WIRE);
    } else {
        const bool published = transaction.requestSeq == 0 || m_controller.vnextBAttachment().respondToI2c(
            transaction.lane, transaction.requestSeq, result, std::span<const uint8_t>(rx.data(), rxCount));
        if (published) m_vnextI2cCompletionCount.fetch_add(1, std::memory_order_relaxed);
    }
    if (vnextTraceEnabled()) std::fprintf(stderr, "[VNEXT_CORE_I2C] electrical done bus=%u ack=%d nack=%u rx=%u\n", bus,
                                          result.addressAck ? 1 : 0, result.firstNack, rxCount);
    wires.current.reset();
    startVnextBElectricalI2cLocked(bus, m_scheduler.nowNsUnlocked());
    completeVnextBElectricalI2cIfDoneLocked(bus); // próxima da fila também pode não ter nada no fio
}

bool McuComponent::earlyI2cStepLocked(const lasec_at_event& event) const {
    if (event.kind != LASEC_AT_KIND_BATCH || event.payload_bytes < 12u + 14u || event.payload[0] != 1) return false;
    const uint32_t bus = event.payload[12] & 15u;
    if (bus >= LASEC_AT_I2C_BUSES || !m_i2cTransferHandler) return false;
    const uint64_t accepted = m_i2cAcceptance[bus];
    // O que começou no circuito termina nele, na ordem.
    return (accepted & LASEC_AT_I2C_DIRECT) != 0 && (accepted & LASEC_AT_I2C_EARLY) != 0 &&
           (accepted & LASEC_AT_I2C_WATCHED) == 0 && !m_vnextBI2c[bus].current && m_vnextBI2c[bus].queued.empty();
}

bool McuComponent::dispatchI2cOperationLocked(uint32_t lane, const lasec_at_event& event, uint64_t nowNs, bool early) {
    auto& attachment = m_controller.vnextBAttachment();
    if (vnextTraceEnabled()) std::fprintf(stderr, "[VNEXT_CORE_I2C] batch lane=%u bytes=%u\n", lane, event.payload_bytes);
    if (event.payload_bytes < 12 || event.payload[0] != 1) { std::fprintf(stderr, "[VNEXT_CORE_I2C] reject envelope\n"); return false; }
    uint16_t opBytes = 0, txBytes = 0, rxBytes = 0;
    std::memcpy(&opBytes, event.payload + 8, sizeof(opBytes));
    if (opBytes < 14 || event.payload_bytes != 12u + opBytes || opBytes > LASEC_AT_EVENT_PAYLOAD - 12u) return false;
    const uint8_t* op = event.payload + 12;
    std::memcpy(&txBytes, op + 2, sizeof(txBytes));
    std::memcpy(&rxBytes, op + 4, sizeof(rxBytes));
    const uint32_t bus = op[0] & 15u, tag = op[0] >> 4, flags = op[1];
    const auto has = [flags](uint32_t bit) { return (flags & bit) != 0; };
    if (bus >= LASEC_AT_I2C_BUSES || txBytes > 32 || rxBytes > 32 || opBytes != 14u + txBytes ||
        (txBytes == 0 && !has(LASEC_AT_I2C_START))) return false;
    if (has(LASEC_AT_I2C_EVENT) && has(LASEC_AT_I2C_READ) && !has(LASEC_AT_I2C_START) && rxBytes == 0) {
        // O firmware decidiu agora o que responde ao byte que o mestre está lendo.
        const bool nack = has(LASEC_AT_I2C_LAST_NACK);
        m_i2cWires[bus].answerLastRead(nack);
        if (QemuModule* module = moduleOf(ModuleKind::I2c, bus))
            module->writeRegisterAt(module->memStart() + LSDN_I2C_CORE_NACK, nack ? 1u : 0u, nowNs);
        // Adiantado o barramento é direto: o motor elétrico do módulo está parado e nenhum pino muda.
        return !early && refreshPinStatesLocked();
    }
    // O QEMU já sabia o resultado (core_i2c_accept): ninguém espera a resposta.
    const bool posted = has(LASEC_AT_I2C_POSTED), byEvent = has(LASEC_AT_I2C_EVENT);
    const uint64_t requestSeq = posted || byEvent ? 0 : std::atomic_ref<const uint64_t>(
        attachment.view().responses[lane].request_seq).load(std::memory_order_acquire);
    if (vnextTraceEnabled()) std::fprintf(stderr, "[VNEXT_CORE_I2C] req=%llu bus=%u flags=%02x tx=%u rx=%u\n",
                 static_cast<unsigned long long>(requestSeq), bus, flags, txBytes, rxBytes);
    if (!requestSeq && !posted && !byEvent) return false;
    m_vnextI2cSubmissionCount.fetch_add(1, std::memory_order_relaxed);
    const auto onCircuit = [&] {
        startOrQueueVnextBElectricalI2cLocked(lane, requestSeq, std::vector<uint8_t>(op, op + opBytes), nowNs);
        return refreshPinStatesLocked();
    };
    // Sem resolvedor de topologia: executa no barramento real em vez de deixar o QEMU sem resposta para sempre.
    // E o que começou no circuito termina nele: uma operação direta passaria à frente das que ainda estão no fio.
    if (!m_i2cTransferHandler || m_vnextBI2c[bus].current) return onCircuit();
    std::array<uint8_t, 32> rx{};
    I2cTransfer transfer{};
    transfer.address = static_cast<uint8_t>(txBytes ? op[14] >> 1 : 0);
    transfer.read = has(LASEC_AT_I2C_READ);
    transfer.start = has(LASEC_AT_I2C_START);
    transfer.stop = has(LASEC_AT_I2C_STOP);
    transfer.txData = op + 15;
    transfer.txSize = txBytes ? txBytes - 1u : 0u;
    transfer.rxData = rx.data();
    transfer.rxSize = rxBytes;
    std::memcpy(&transfer.periodNs, op + 6, sizeof(transfer.periodNs));
    transfer.periodNs &= UINT32_MAX; // [63:32]: o tempo baixo de SCL
    transfer.wireStop = has(LASEC_AT_I2C_WIRE_STOP);
    transfer.lastReadNack = has(LASEC_AT_I2C_LAST_NACK);
    transfer.startOnly = txBytes == 0;
    transfer.startSent = has(LASEC_AT_I2C_SPLIT);
    auto& traceRecorder = lasecsimul::trace::Recorder::instance();
    const uint64_t encodedTraceTransaction = lasecsimul::trace::vnextI2cTraceTransaction(lane, requestSeq);
    const uint64_t traceTransaction = encodedTraceTransaction != 0 ? encodedTraceTransaction : traceRecorder.nextTransaction();
    traceRecorder.setCurrentI2cRequest(traceTransaction);
    traceRecorder.setRuntimeIdentity(m_controller.runtimeIdentity());
    const I2cTransferResult result = m_i2cTransferHandler(m_componentIndex, bus, transfer);
    if (vnextTraceEnabled()) std::fprintf(stderr, "[VNEXT_CORE_I2C] result handled=%d ack=%d rx=%u nack=%u\n",
                 result.handled ? 1 : 0, result.addressAck ? 1 : 0, result.rxSize, result.firstNack);
    if (result.handled)
        traceRecorder.record(lasecsimul::trace::EventType::CoreI2cCompletionPublished, traceTransaction, traceTransaction, m_scheduler.nowNs());
    traceRecorder.setCurrentI2cRequest(0);
    traceRecorder.setRuntimeIdentity({});
    // O fast path só vale quando o barramento é indistinguível de uma transferência direta (só dispositivos I2C, túneis e
    // resistores). Com instrumento, ou dispositivo sem i2c_transfer, a transação roda no circuito, como no chip.
    if (!result.handled) return onCircuit();
    if (byEvent && !posted) {
        const bool ack = result.firstNack == UINT32_MAX && (result.addressAck || !transfer.start);
        replyToI2cByEventLocked(bus, (tag << 12) | (rxBytes ? rx[rxBytes - 1u] : 0u) | (ack ? 1u << 8 : 0u) | (result.stretchNs << 16));
        return false;
    }
    if (posted || attachment.respondToI2c(lane, requestSeq, result, std::span<const uint8_t>(rx.data(), std::min<uint32_t>(result.rxSize, 32u))))
        m_vnextI2cCompletionCount.fetch_add(1, std::memory_order_relaxed);
    return false;
}

McuComponent::PollStep McuComponent::pollAndDispatchPendingEvents(
    uint64_t nowNs, std::vector<DeferredSchedulerCall>* deferred, bool schedulerLockHeld) {
    if (m_controller.vnextBActive()) {
        // Entradas que mudaram por outro caminho (ex.: GPIO matrix reroteada) tambÃ©m precisam
        // chegar ao snapshot antes de o firmware ler GPIO_IN de novo.
        publishVnextBGpioInputsLocked();
        // PLAN_MTTCG_VNEXT_B_CAUSALITY.md sections 9/10: temporal-merge arbiter across lanes,
        // future-event deferral via the same schedulePollAt() mechanism the legacy transport
        // already uses (weak-lifetime + generation-deduplicated, see schedulePollAt() above --
        // reused as-is, not reimplemented), and a bounded per-turn drain budget so one wake can
        // never abandon backlog nor monopolize the Scheduler.
        auto& attachment = m_controller.vnextBAttachment();
        const uint32_t laneCount = attachment.view().control->lane_count;
        const uint64_t originNs = m_qemuTimeOriginNs.load(std::memory_order_relaxed);
        // Lockstep: a sequÃªncia Ã© lida ANTES do instante e das filas -- tudo que o QEMU publicou
        // antes dela Ã© visto (e despachado ou agendado) nesta chamada; sÃ³ entÃ£o ela Ã© ecoada.
        const bool lockstep = m_controller.lockstep();
        const uint64_t observedSyncSeq = lockstep ? attachment.artifactSyncSeq() : 0;

        // R3c heartbeat: read on every call (independent of whether any lane has anything to
        // arbitrate), forward-only via qemu::advanceMonotonicNs() (see its doc-comment: this is
        // exactly what makes repeated/coalesced doorbell-driven reads of the same or an older
        // watermark safe to call unconditionally). load-acquire pairs with QEMU's store-release
        // in vnext_heartbeat_cb().
        {
            const uint64_t heartbeatNow =
                std::atomic_ref<const uint64_t>(attachment.view().control->artifact_virtual_time_ns)
                    .load(std::memory_order_acquire);
            const bool heartbeatAdvanced = qemu::advanceMonotonicNs(m_vnextBHeartbeatWatermarkNs, heartbeatNow);
            lasecsimul::simulation::diag::ProvenanceTracker::instance().recordHeartbeatSample(
                heartbeatAdvanced, heartbeatNow);
            if (heartbeatAdvanced) {
                m_scheduler.notifyAdvanceLimitChanged();
            }
        }

        // Single per-lane, per-kind dispatch: unchanged from the prior implementation except
        // that it now operates on one already-selected (lane, event) pair instead of iterating
        // lanes itself. Returns true if the electrical output fingerprint changed.
        bool deferredDue = false; // saiu um adiado com prazo: ele pode ter posto um despertar em dia
        auto dispatchOneEvent = [&](uint32_t lane, const lasec_at_event& event) -> bool {
            lasecsimul::simulation::diag::ProvenanceTracker::instance().recordDispatchedEventKind(event.kind);
            if (event.kind == 3 && event.payload_bytes == sizeof(uint64_t) * 2) {
                uint64_t requestSeq = 0, address = 0;
                std::memcpy(&requestSeq, event.payload, sizeof(requestSeq));
                std::memcpy(&address, event.payload + sizeof(requestSeq), sizeof(address));
                uint64_t value = 0;
                if (address != 0) {
                    lasecsimul::simulation::diag::ProvenanceTracker::instance().recordMmioRead(address);
                    if (QemuModule* module = findModule(address)) value = module->readRegister(address);
                }
                attachment.respondToRequest(lane, requestSeq, value);
                return false;
            }
            if (event.kind == LASEC_AT_KIND_BATCH) return dispatchI2cOperationLocked(lane, event, nowNs);
            WriteRun run;
            uint64_t address = 0, value = 0;
            if (event.kind == LASEC_AT_KIND_WRITE_RUN) {
                if (event.payload_bytes <= LASEC_AT_WRITE_RUN_HEADER || event.payload_bytes > LASEC_AT_EVENT_PAYLOAD) return false;
                std::memcpy(&run.base, event.payload + sizeof(address), sizeof(run.base));
                std::memcpy(&run.step, event.payload + sizeof(address) + sizeof(run.base), sizeof(run.step));
                run.data = event.payload + LASEC_AT_WRITE_RUN_HEADER;
                run.count = event.payload_bytes - LASEC_AT_WRITE_RUN_HEADER;
            } else {
                const bool held = (event.flags & LASEC_AT_FLAG_DEFERRED) != 0;
                if (event.kind != LASEC_AT_KIND_WRITE || event.payload_bytes != sizeof(uint64_t) * (held ? 3 : 2)) return false;
                std::memcpy(&value, event.payload + sizeof(address), sizeof(value));
                uint64_t untilNs = 0;
                if (held) std::memcpy(&untilNs, event.payload + 2 * sizeof(uint64_t), sizeof(untilNs));
                if (untilNs == UINT64_MAX) {
                    // So' configuracao que o proximo evento usa: nada no circuito nem nos despertares muda.
                    std::memcpy(&address, event.payload, sizeof(address));
                    lasecsimul::simulation::diag::ProvenanceTracker::instance().recordGpioWrite(address);
                    if (QemuModule* module = findModule(address))
                        module->writeRegisterAt(address, value, vnextEventTimeNs(originNs, event.timestamp_ns));
                    return false;
                }
                deferredDue = deferredDue || held;
            }
            std::memcpy(&address, event.payload, sizeof(address));
            lasecsimul::simulation::diag::ProvenanceTracker::instance().recordGpioWrite(address);
            if (vnextTraceEnabled()) std::fprintf(stderr, "[VNEXT_CORE_WRITE] addr=%llx value=%llx event_ns=%llu now_ns=%llu wall_ns=%llu\n",
                             static_cast<unsigned long long>(address), static_cast<unsigned long long>(value),
                             static_cast<unsigned long long>(vnextEventTimeNs(originNs, event.timestamp_ns)),
                             static_cast<unsigned long long>(nowNs),
                             static_cast<unsigned long long>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                 std::chrono::steady_clock::now().time_since_epoch()).count()));
            if (address == m_guestInterface.digital_reset_address) {
                socDigitalResetLocked(address, value, vnextEventTimeNs(originNs, event.timestamp_ns));
            } else if (QemuModule* module = findModule(address)) {
                const uint64_t atNs = vnextEventTimeNs(originNs, event.timestamp_ns);
                // O que ja' passou pelo fio do SPI chega aos escravos antes desta escrita (CS, D/C, fim da transacao).
                advanceWiresLocked(atNs, schedulerLockHeld ? WireMoment::Settle : WireMoment::Event);
                for (uint32_t i = 0; i < run.count; ++i)
                    module->writeRegisterAt(address, run.value(i, value), atNs);
                collectSpiWireLocked(*module);
                if (module->kind() == ModuleKind::Usart) forwardUartFramesLocked(deferred);
            }
            return refreshPinStatesLocked();
        };

        // Bounded per turn: must not monopolize the Scheduler (section 9.4), but on exhaustion
        // must request an immediate continuation rather than silently deferring to the next
        // doorbell, which may not come if the guest is waiting on THIS turn's responses.
        constexpr uint32_t kMaxEventsPerTurn = 256;
        bool changed = false;
        uint32_t dispatchedCount = 0;
        bool budgetExhausted = false;
        // Uma mudanÃ§a elÃ©trica por settle: escritas de GPIO sÃ£o aplicadas na hora no mÃ³dulo, entÃ£o
        // despachar CLK=1 e CLK=0 na mesma rodada apagava o pulso antes de o solver vÃª-lo (SPI por
        // bit-bang chegava sem bordas ao display). Mesmo princÃ­pio do caminho legado ("dirty
        // primeiro", ver pollStepLocked()): depois de uma mudanÃ§a, devolve o controle para o
        // chamador marcar dirty/assentar e continua na prÃ³xima rodada (now+1 ns).
        bool yieldForSettle = false;
        // Eventos adiados (LASEC_AT_FLAG_DEFERRED): saem na ordem da fila, com o proprio instante, junto com
        // o primeiro evento que pede o circuito -- sozinhos nao agendam nada (laneBoundaryNs).
        uint32_t deferredCount = 0;
        // Uma resposta adiantada sai já: um QEMU parado só por ela não espera a publicação do tempo.
        bool answeredEarly = false;
        const auto laneBoundaries = [&] {
            std::array<qemu::VnextBLanePeek, LASEC_AT_MAX_LANES> boundaries{};
            for (uint32_t lane = 0; lane < laneCount; ++lane)
                if (const auto boundaryNs = attachment.laneBoundaryNs(lane))
                    boundaries[lane] = {true, vnextEventTimeNs(originNs, *boundaryNs)};
            return boundaries;
        };
        for (;;) {
            std::array<qemu::VnextBLanePeek, LASEC_AT_MAX_LANES> peeks{};
            for (uint32_t lane = 0; lane < laneCount; ++lane) {
                if (const auto headNs = attachment.laneHeadNs(lane)) {
                    peeks[lane] = {true, vnextEventTimeNs(originNs, *headNs)};
                }
            }
            qemu::VnextBArbiterDecision decision =
                qemu::selectNextLaneEvent(std::span<const qemu::VnextBLanePeek>(peeks.data(), laneCount), nowNs);
            if (!decision.hasCandidate) break;
            if (!decision.ready && dispatchedCount + deferredCount < kMaxEventsPerTurn) {
                // A cabeça mais cedo de todas as filas é um passo de um barramento I2C que só depende do que o MCU lhe
                // mandou (LASEC_AT_I2C_EARLY): responde agora, sem esperar o relógio. Com outras placas atrás dele, o
                // relógio podia estar longe, e o guest parava a cada byte esperando por elas.
                const std::optional<lasec_at_event> head = attachment.peekLane(decision.lane);
                if (head && earlyI2cStepLocked(*head)) {
                    const auto consumed = attachment.consumeLane(decision.lane);
                    if (!consumed || consumed->timestamp_ns != head->timestamp_ns) break;
                    m_nextPendingEventNs.store(0, std::memory_order_relaxed);
                    if (qemu::advanceMonotonicNs(m_latestVnextBVirtualTimeNs, consumed->timestamp_ns))
                        m_scheduler.notifyAdvanceLimitChanged();
                    dispatchI2cOperationLocked(decision.lane, *consumed, vnextEventTimeNs(originNs, consumed->timestamp_ns), true);
                    ++dispatchedCount;
                    answeredEarly = true;
                    continue;
                }
            }
            if (!decision.ready) {
                peeks = laneBoundaries();
                decision = qemu::selectNextLaneEvent(std::span<const qemu::VnextBLanePeek>(peeks.data(), laneCount), nowNs);
                if (!decision.hasCandidate || decision.ready) break;
                // Future head: publish the boundary for pacing (never advance
                // m_latestVnextBVirtualTimeNs here -- only a dispatched event may do that, same
                // invariant the legacy transport already enforces) and schedule a callback for
                // exactly that instant. Do not consume anything, do not loop further this turn.
                const uint64_t previous =
                    m_nextPendingEventNs.exchange(decision.timestampNs, std::memory_order_relaxed);
                if (previous != decision.timestampNs) m_scheduler.notifyAdvanceLimitChanged();
                schedulePollAt(decision.timestampNs, deferred, schedulerLockHeld);
                break;
            }
            if (dispatchedCount + deferredCount >= kMaxEventsPerTurn) {
                budgetExhausted = true;
                break;
            }
            const auto consumed = attachment.consumeLane(decision.lane);
            if (!consumed || vnextEventTimeNs(originNs, consumed->timestamp_ns) != decision.timestampNs) {
                // Protocol error (section 10.1 point 6): the consumed head no longer matches
                // what was just peeked and selected. Single-consumer operation under
                // m_callbackState->mutex makes this unreachable in practice; surface it instead
                // of silently proceeding with a different, unselected entry.
                std::fprintf(stderr, "[VNEXT_CORE] protocol error: consumed head diverged from "
                                      "selected peek on lane=%u\\n", decision.lane);
                break;
            }
            m_nextPendingEventNs.store(0, std::memory_order_relaxed);
            {
                // Stores the RAW (session-relative) timestamp_ns, matching m_latestVirtualTimePs's
                // own convention exactly (that field holds raw simuTimePs, not origin-adjusted --
                // see qemuEventTimeNs() being applied at *read* time in pacingPositionNs() and
                // latestVirtualTimeNs() below, never at write time). Storing the origin-adjusted
                // absolute value here instead would silently break latestVirtualTimeNs(), which
                // every session-progress caller (including the pacing-sync test) reads directly.
                if (qemu::advanceMonotonicNs(m_latestVnextBVirtualTimeNs, consumed->timestamp_ns)) {
                    m_scheduler.notifyAdvanceLimitChanged();
                }
            }
            const bool electricalChange = dispatchOneEvent(decision.lane, *consumed);
            changed = electricalChange || changed;
            if ((consumed->flags & LASEC_AT_FLAG_DEFERRED) != 0 && !electricalChange) ++deferredCount;
            else ++dispatchedCount;
            if (electricalChange) {
                yieldForSettle = true;
                m_changeAwaitingStamp = true;
                break;
            }
        }
        // scheduleNextPoll() (nowNs()+1, not schedulePollAt(nowNs, ...)): scheduling exactly at
        // the current instant risks the Scheduler treating it as already-due and invoking the
        // callback synchronously/immediately within this same call stack -- observed live as a
        // std::recursive_mutex "resource deadlock would occur" once the recursion depth exceeded
        // its limit. This is the same livelock this codebase already solved once, see
        // scheduleNextPoll()'s own +1ns comment above.
        if (budgetExhausted) scheduleNextPoll(deferred, schedulerLockHeld);
        if (answeredEarly) attachment.flushSignal();

        // Safe acknowledge (PLAN_MTTCG_VNEXT_B_CAUSALITY.md section 10.4, steps 1-5, EVIDENCE.md
        // H143/E144): drain first (above), THEN clear the notification flag, THEN re-arbitrate
        // with acquire semantics so a publish racing the ack is still caught -- never rely on a
        // second doorbell transition for backlog that was already in the ring, and never busy-
        // loop when only a future head remains (10.4 step 5: "se houver somente evento futuro,
        // manter o callback temporal; nÃ£o criar busy loop").
        //
        // E143/E144 (EVIDENCE.md, 2026-09-08; H143): the previous form of this block used
        // hasPendingLaneEvents() (write_seq != read_seq on any lane) to decide whether to
        // request an immediate repoll -- true whether the remaining head is ready now OR still
        // the same future head the main loop above just deferred, since it cannot tell the two
        // apart. Treating both the same way (an unconditional scheduleNextPoll(), i.e. now+1ns)
        // directly violates plan section 10.4 step 5 above: now+1ns is always earlier than any
        // real future deadline, so it always wins schedulePollAt()'s own "only preempt if
        // strictly earlier" generation-bump check, permanently invalidating the correct callback
        // just installed and replacing it with an immediate one that finds the exact same future
        // head and repeats -- a busy loop (proven: E143's isolated RED, and m_pollGeneration
        // measured ~1000-1200 per real 5s window against the E141 candidate). E144 corrected the
        // earlier classification: E132-E's historical "session_restart_stress_test 15/15" ran a
        // Release build; E142/E143 had been rebuilding and running Debug, which is slow enough
        // per storm iteration that it cannot grind past the busy loop within a 5s window, while
        // Release is fast enough to (verified: Release passes 3/3 with this exact bug still
        // present, submissions~750 each run) -- a real, plan-violating, wasteful busy loop that
        // Release happens not to be blocked by today, not a phantom. Fixed by re-arbitrating for
        // real instead of guessing from hasPendingLaneEvents() alone: re-peek every lane
        // (acquire, same as the main loop) and run the same pure policy function the main loop's
        // "future head" branch already conceptually implements, so the decision distinguishes
        // no-candidate / ready-now / still-future exactly like the main loop does. See
        // VnextBArbiter.hpp's decidePostAckRearm() (the pure policy, unit-tested in
        // VnextBArbiterTest.cpp's H143 RED/GREEN cases) for the policy this mirrors.
        const bool notified = attachment.notificationPending();
        if (notified) attachment.acknowledgeNotification();
        // Depois de ceder para o settle, sÃ³ hÃ¡ o que continuar se ainda houver evento nas filas
        // (relido depois do ack, como o rearm abaixo). Um poll vazio em now+1 virava, no lockstep,
        // um horizonte 1 ns Ã  frente e uma sincronizaÃ§Ã£o a mais por escrita.
        // O proximo evento no futuro e' esperado no instante dele, nao em now+1.
        if (!budgetExhausted) {
            const std::array<qemu::VnextBLanePeek, LASEC_AT_MAX_LANES> postAckPeeks = laneBoundaries();
            const qemu::VnextBRearmDecision rearm = qemu::decidePostAckRearm(
                std::span<const qemu::VnextBLanePeek>(postAckPeeks.data(), laneCount), nowNs, budgetExhausted);
            switch (rearm.action) {
            case qemu::VnextBRearmAction::None:
                // No candidate at all (the drain loop above already consumed everything ready
                // and nothing remains, future or otherwise): nothing to reschedule.
                break;
            case qemu::VnextBRearmAction::Immediate:
                // A concurrent publish landed a ready event (possibly on a different lane)
                // between the drain loop's last empty check and the ack above; request an
                // immediate repoll rather than trusting a doorbell that may already have been
                // coalesced away by acknowledgeNotification() just now.
                scheduleNextPoll(deferred, schedulerLockHeld);
                break;
            case qemu::VnextBRearmAction::At:
                // Still (or again) future-only. schedulePollAt() itself is the only thing
                // allowed to decide whether this preempts the callback already installed above:
                // a no-op if this timestamp is the same or later (the common case -- it is
                // literally the same undrained head), a legitimate earlier-deadline preemption
                // if a concurrently-published event elsewhere is genuinely sooner. Never now+1ns.
                {
                    const uint64_t previous =
                        m_nextPendingEventNs.exchange(rearm.atTimestampNs, std::memory_order_relaxed);
                    if (previous != rearm.atTimestampNs) m_scheduler.notifyAdvanceLimitChanged();
                    schedulePollAt(rearm.atTimestampNs, deferred, schedulerLockHeld);
                }
                break;
            }
        }

        if (lockstep && lockstepTraceEnabled() &&
            observedSyncSeq != m_lockstepObservedSyncSeq.load(std::memory_order_relaxed)) {
            g_lockstepTrace.observedNs = steadyNowNs();
            const uint64_t wake = g_lockstepTrace.wakeNs.exchange(0);
            if (wake) g_lockstepTrace.wakeToObserveNs += g_lockstepTrace.observedNs - wake;
        }
        if (lockstep) m_lockstepObservedSyncSeq.store(observedSyncSeq, std::memory_order_release);
        // O que stamp() faz depois de cada evento, quando nenhum stamp vem a seguir (de dentro dele,
        // schedulerLockHeld, ele mesmo o faz).
        if (dispatchedCount > 0 && !schedulerLockHeld) {
            publishVnextBGpioInputsLocked();
            if ((m_guestInputFlags & LSDN_GUEST_INPUTS_STALE) != 0) m_changeAwaitingStamp = true; // stamp() entrega todas
            if (!m_changeAwaitingStamp) scheduleWakeupsForAllModules(nowNs, schedulerLockHeld, deferred);
        }
        if (deferredDue && dispatchedCount == 0 && !m_changeAwaitingStamp && !schedulerLockHeld)
            scheduleWakeupsForAllModules(nowNs, schedulerLockHeld, deferred);
        if (dispatchedCount > 0 || budgetExhausted || yieldForSettle) return PollStep::DispatchedReady;
        if (m_nextPendingEventNs.load(std::memory_order_relaxed) != 0) return PollStep::DeferredFuture;
        (void)changed; // electrical-change tracking retained for parity/diagnostics; the return
                        // value no longer depends on it -- dispatchedCount already reflects every
                        // consumed event, including ones that don't move the electrical output.
        return PollStep::NoEvent;
    }
    qemu::QemuArenaBridge& arenaBridge = m_controller.arenaBridge();
    if (!arenaBridge.isOpen()) return PollStep::NoEvent;
    // PERF-13 (protocolo v3, ver qemu_arena_abi.h): a arena agora tem uma fila de escritas/
    // heartbeat, nÃ£o mais um slot Ãºnico -- mas este caminho (chamado de dentro de stamp(), uma
    // vez por iteraÃ§Ã£o de Newton) continua processando no mÃ¡ximo um evento por chamada de
    // propÃ³sito: mantÃ©m cada stamp() rÃ¡pido e deixa o esvaziamento de rajadas maiores pra
    // onPollEvent()/runBackgroundPollLoop() (que jÃ¡ drenam a fila inteira em loop quando o
    // Scheduler estÃ¡ rodando em background, ver PERF-12) -- um laÃ§o aqui dentro sÃ³ duplicaria
    // esse trabalho e prenderia stamp() por mais tempo sem necessidade.
    const qemu::QemuPollResult result = arenaBridge.poll();
    if (!result.hasEvent || !result.event) return PollStep::NoEvent;
    const uint64_t eventNs = qemuEventTimeNs(m_qemuTimeOriginNs.load(std::memory_order_relaxed), result.event->simuTimePs);
    // Uma stamp causada por outra parte do circuito nÃ£o pode antecipar o relÃ³gio virtual do QEMU.
    // A entrada permanece na fila; onPollEvent() jÃ¡ estÃ¡ agendado para consumi-la no instante certo.
    if (eventNs > nowNs && !m_syntheticArenaForTesting) return PollStep::DeferredFuture;
    // Estampada logo a seguir por este mesmo stamp(); a prÃ³xima mudanÃ§a espera o settle terminar.
    if (dispatchArenaEvent(*result.event, m_syntheticArenaForTesting ? nowNs : anchorLegacyEventTimeLocked(eventNs, nowNs)))
        m_changeAwaitingStamp = true;
    return PollStep::DispatchedReady;
}

/* Achado 2026-12-01 (UART do ESP32 perdia tudo depois dos primeiros 128 bytes no boot, sem
 * travar o firmware): a origem do tempo do QEMU e' o Scheduler::nowNs() no INICIO de
 * loadFirmwareLocked(), mas a extensao (e os benchmarks) abrem a execucao antes de carregar o
 * firmware, e o MCU sem nenhum evento despachado fica fora do teto de pacing
 * (computeSlowestMcuPositionNs). Enquanto o processo QEMU subia, o Core corria sozinho -- 5 s
 * simulados com realTimeRate 0. Os eventos do boot chegavam entao no PASSADO do Core: despachados
 * na hora, com o QEMU livre, enquanto o Scheduler, ja' alem do tempo do MCU, ficava parado ate' o
 * guest alcanca-lo. Os despertares do adaptador (os bits da UART, agendados no instante do evento)
 * so' rodavam quando ele voltava a andar; ate' la' o FIFO de TX do adaptador (128) enchia e os bytes
 * seguintes eram descartados. Nada deste MCU chegou ao circuito antes do primeiro despacho, entao
 * deslocar a origem para esse evento cair em `nowNs` so' diz que o chip ligou quando o QEMU de fato
 * comecou -- daqui em diante o tempo do guest e o do Core andam juntos. Evento no futuro (o Core
 * atras) nao muda nada: espera o Scheduler la', como sempre. Arena sintetica fica de fora: os testes
 * montam simuTime a partir de qemuTimeOriginNsForTesting(). */
uint64_t McuComponent::anchorLegacyEventTimeLocked(uint64_t eventNs, uint64_t nowNs) {
    if (m_legacyOriginAnchored || m_syntheticArenaForTesting) return eventNs;
    m_legacyOriginAnchored = true;
    if (eventNs >= nowNs) return eventNs;
    m_qemuTimeOriginNs.fetch_add(nowNs - eventNs, std::memory_order_relaxed);
    m_scheduler.notifyAdvanceLimitChanged();
    return nowNs;
}

bool McuComponent::dispatchArenaEvent(const qemu::QemuArenaEvent& event, uint64_t eventTimeNs) {
    qemu::QemuArenaBridge& arenaBridge = m_controller.arenaBridge();
    if (!arenaBridge.isOpen()) return false;
    uint64_t readValue = 0;
    if (event.simuAction == LSDN_SIM_WRITE) {
        if (event.regAddr == m_guestInterface.digital_reset_address) {
            socDigitalResetLocked(event.regAddr, event.regData, eventTimeNs);
        } else if (QemuModule* module = findModule(event.regAddr)) {
            advanceWiresLocked(eventTimeNs, WireMoment::Event);
            module->writeRegisterAt(event.regAddr, event.regData, eventTimeNs);
            collectSpiWireLocked(*module);
        }
    } else if (event.simuAction == LSDN_SIM_READ) {
        if (QemuModule* module = findModule(event.regAddr)) readValue = module->readRegister(event.regAddr);
    }

    // O ACK Ã© determinado pela ORIGEM. QEMUs anteriores ao ajuste de protocolo ainda publicam
    // SIM_FREQ no slot Ãºnico; usar acknowledgeWrite() nesse caso pode avanÃ§ar uma entrada da fila
    // que chegou entre poll() e este ponto, descartando-a sem dispatch.
    if (event.fromQueue) {
        arenaBridge.acknowledgeWrite();
    } else if (event.simuAction == LSDN_SIM_READ) {
        arenaBridge.acknowledgeRead(readValue);
    } else {
        arenaBridge.acknowledgeEventSlot();
    }
    return refreshPinStatesLocked();
}

void McuComponent::stamp(MnaMatrixView& matrix) {
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    ++m_stampCount;
    lasecsimul::simulation::diag::ProvenanceTracker::instance().recordStampEntry(m_componentIndex);
    // MantÃ©m o contrato de chamadas que marcam o MCU dirty explicitamente (testes sintÃ©ticos,
    // hosts ABI e futuras fontes de interrupÃ§Ã£o). O poll periÃ³dico continua desacoplado do MNA:
    // ele sÃ³ marca dirty quando a saÃ­da elÃ©trica muda.
    // schedulerLockHeld=true: stamp() runs inside Scheduler::runUntil()'s settle loop, which
    // holds Scheduler::m_mutex throughout (same reasoning as this function's own
    // scheduleWakeupsForAllModules(..., true) call below -- see schedulePollAt()'s doc-comment).
    // Se uma mudanÃ§a elÃ©trica jÃ¡ despachada (VNEXT_B ou LEGACY) ainda nÃ£o foi estampada, estampa-a
    // primeiro (o laÃ§o de pinos abaixo); a prÃ³xima sai no poll de continuaÃ§Ã£o, depois deste solve.
    const PollStep pollStepResult = m_changeAwaitingStamp
        ? PollStep::DispatchedReady
        : m_changeAwaitingSettle.load(std::memory_order_acquire)
            ? PollStep::DeferredFuture
            : pollAndDispatchPendingEvents(m_scheduler.nowNsUnlocked(), nullptr, true);
    lasecsimul::simulation::diag::ProvenanceTracker::instance().recordPollOutcome(
        pollStepResult == PollStep::DispatchedReady, pollStepResult == PollStep::DeferredFuture,
        pollStepResult == PollStep::NoEvent);

    // Ponte pino<->matriz, genÃ©rica (ver doc da classe): pra cada PinMapping, pergunta ao mÃ³dulo
    // responsÃ¡vel (nunca sabe qual chip Ã©) se aquele bit estÃ¡ em modo saÃ­da -- se sim, dirige o
    // pino real; se nÃ£o, lÃª a tensÃ£o atual do pino e alimenta de volta no mÃ³dulo (pra uma leitura
    // de registrador futura, ex: GPIO_IN_REG, devolver o valor certo). Estado e entradas vÃ£o em
    // lote, uma chamada de cada por mÃ³dulo: todo estado Ã© lido antes das entradas desta rodada
    // (uma entrada sÃ³ muda uma saÃ­da por wakeup do perifÃ©rico, ver get_pin_states em mcu_abi.h).
    refreshPinStatesLocked();
    // Depois de um solve, cada tensao que mudou ja' vai direto ao modulo (applyNodeVoltages). Todas, so' quando o
    // modulo as perdeu (reset, pad reroteado) ou, para uma deriva menor que a do passo, a cada milissegundo.
    const uint64_t stampNs = m_scheduler.nowNsUnlocked();
    const bool feedAll = m_feedAllPins || !m_controller.vnextBActive() || stampNs < m_allPinsFedNs ||
                         stampNs - m_allPinsFedNs >= 1'000'000 || (m_guestInputFlags & LSDN_GUEST_INPUTS_STALE) != 0;
    if (feedAll) {
        m_feedAllPins = false;
        m_allPinsFedNs = stampNs;
    }
    const std::span<const PinMapping> mappings = m_adapter->pinMap();
    for (size_t i = 0; i < m_pins.size(); ++i) {
        const PinMapping& mapping = mappings[i];
        if (mapping.moduleKind == ModuleKind::Reset) {
            stampResetPin(matrix, m_pins[i]);
            continue;
        }
        if (m_pinBatchByPin[i] == kNoPinBatch) {
            // Sem mÃ³dulo concreto pra essa faixa ainda (ex: UART0_RX/TX -- sÃ³ GPIO estÃ¡
            // implementado nesta versÃ£o, ver Esp32Adapter::createModules()) -- mesma rede de
            // seguranÃ§a do ramo "entrada" abaixo: nunca deixar uma linha inteiramente zerada.
            matrix.addConductanceToGround(m_pins[i], kFloatingConductance);
            continue;
        }

        const uint8_t state = m_pinStates[i];
        if ((state & QemuModule::kPinAnalog) != 0 && m_pinAnalog[i].ohms > 0.0) {
            // Fonte analogica do periferico (sensor de toque medindo, DAC): o equivalente de Norton, e a
            // tensao do pad continua indo ao modulo -- quem a dirige tambem a mede.
            matrix.addConductanceToGround(m_pins[i], 1.0 / m_pinAnalog[i].ohms);
            matrix.addCurrentToGround(m_pins[i], m_pinAnalog[i].volts / m_pinAnalog[i].ohms);
        } else if ((state & QemuModule::kPinOutputEnabled) != 0) {
            const double targetVolts = (state & QemuModule::kPinOutputHigh) != 0 ? kDriveHighVolts : 0.0;
            matrix.addConductanceToGround(m_pins[i], kDriveConductance);
            matrix.addCurrentToGround(m_pins[i], targetVolts * kDriveConductance);
        } else {
            // Alta impedÃ¢ncia (nÃ£o baixa o pino de propÃ³sito -- quem estiver do outro lado do
            // fio decide o nÃ­vel) MAS nunca zero: um pino sem fio nenhum (a maioria, a maior
            // parte do tempo) cairia numa linha zerada da matriz -- sistema singular, mesmo bug
            // jÃ¡ corrigido em WaveGen::stamp() pro pino "gnd" nÃ£o-bipolar (ver doc lÃ¡).
            //
            // kDriveConductance/kFloatingConductance agora sÃ£o as impedÃ¢ncias REAIS de `IoPin` do
            // SimulIDE (40Î©/1e7Î©, ver comentÃ¡rio no .hpp) -- spread ~2.5e5, a MESMA ordem de
            // grandeza que o SimulIDE opera sem nenhum "colchÃ£o" especial, mesmo com um MCU de
            // dezenas de pinos flutuando ao mesmo tempo. O valor antigo (1e6/1e-6, spread 1e12) era
            // inflado de propÃ³sito sÃ³ pra manter `rcond()` longe do piso de rejeiÃ§Ã£o de
            // `CircuitGroup::singular()` (<= 1e-14) -- mas por nÃ£o ter correspondÃªncia fÃ­sica
            // nenhuma, deixava o grupo perigosamente perto desse piso sempre que compartilhava
            // `CircuitGroup` com um componente nÃ£o-linear em convergÃªncia (ex: `DiodeLegArray` do
            // LED do usuÃ¡rio), causando reset fantasma do RST/EN sincronizado com o toggle do GPIO
            // (achado 2026-07-17). Valores fÃ­sicos reais sÃ£o estruturalmente mais seguros aqui, nÃ£o
            // menos -- nÃ£o dependem de um spread artificial pra ficar bem-condicionados.
            //
            // Pull-up/pull-down INTERNO (ex: IO_MUX FUN_PU/FUN_PD do ESP32, ver
            // `QemuModule::pullState()`): quando o firmware habilita, o pino deixa de ser
            // puramente flutuante -- mesmo princÃ­pio elÃ©trico do pull-up dedicado do RST/EN
            // (`stampResetPin()`), sÃ³ que condicionado ao registrador real em vez de sempre-ligado.
            // Os dois juntos (pull-up E pull-down habilitados ao mesmo tempo, config incomum mas
            // fisicamente vÃ¡lida) simplesmente somam as duas stamps -- resultado real Ã© um divisor
            // de tensÃ£o mais forte, nÃ£o um erro a ser resolvido aqui.
            const bool pullUp = (state & QemuModule::kPinPullUp) != 0;
            const bool pullDown = (state & QemuModule::kPinPullDown) != 0;
            if (pullUp) {
                matrix.addConductanceToGround(m_pins[i], kWeakPullConductance);
                matrix.addCurrentToGround(m_pins[i], kDriveHighVolts * kWeakPullConductance);
            }
            if (pullDown) {
                matrix.addConductanceToGround(m_pins[i], kWeakPullConductance);
            }
            if (!pullUp && !pullDown) {
                matrix.addConductanceToGround(m_pins[i], kFloatingConductance);
            }
        }
        if (!feedAll) continue;
        // Pino dedicado de uma USART sem nada ligado (o UART0_RX quando o circuito usa o pad GPIO3,
        // como a WROOM32): no chip o sinal tem um pad sÃ³, e um pino solto em 0 V sobrescrevia, a
        // cada stamp, o nÃ­vel que o pad roteado entrega -- a USART nunca via o start bit.
        if (mapping.moduleKind == ModuleKind::Usart && pinIsolatedLocked(i)) continue;
        // O pad de um pino dirigido continua ligado a entrada (digitalRead de uma saida le o pad).
        PinBatch& batch = m_pinBatches[m_pinBatchByPin[i]];
        batch.inputBits.push_back(mapping.bitOrLine);
        batch.inputVoltages.push_back(pinIsolatedLocked(i) ? isolatedPinVoltsLocked(i) : matrix.getNodeVoltage(m_pins[i]));
    }
    if (feedAll) for (PinBatch& batch : m_pinBatches) feedPinVoltagesLocked(batch);
    m_isolatedVoltageStale = false;
    // LEGACY: a mudanÃ§a entrou na matriz; a prÃ³xima espera o fim deste settle (onSettleFinished()). O
    // VNEXT_B continua pelo poll que agendou ao ceder (now+1, depois deste settle).
    if (m_changeAwaitingStamp && !m_controller.vnextBActive())
        m_changeAwaitingSettle.store(true, std::memory_order_release);
    m_changeAwaitingStamp = false;
    publishVnextBGpioInputsLocked();
    scheduleWakeupsForAllModules(m_scheduler.nowNsUnlocked(), true);
}

void McuComponent::loadFirmware(const std::filesystem::path& firmwarePath, const std::string& arenaName,
                                 const std::string& qemuBinaryOverride, McuDebugOptions debug,
                                 RuntimeLaunchIdentity identity) {
    // TambÃ©m permite recarregar firmware enquanto o watcher estÃ¡ aguardando o prÃ³ximo timestamp.
    stopPolling();
    // Achado 2026-07-21 (mesma classe de bug do doc-comment de DeferredSchedulerCall no .hpp):
    // loadMcuFirmware/stopMcuFirmware chamam isto direto de CoreApplication::handleMessage, na
    // thread de IPC -- NÃƒO na thread do Scheduler. Se startPolling()/markDirty() chamassem o
    // Scheduler direto aqui, segurando m_callbackState->mutex, e a thread do Scheduler estivesse
    // em stamp() deste MESMO MCU nesse instante (Scheduler::m_mutex -> CallbackState::mutex), as
    // duas travariam. loadFirmwareLocked() sÃ³ ANEXA em `deferred`; disparamos aqui, uma vez, jÃ¡
    // fora do lock (chamador Ãºnico e nÃ£o-reentrante -- ver as bordas de onEvent(), que chamam
    // loadFirmwareLocked() direto pelo motivo oposto).
    std::vector<DeferredSchedulerCall> deferred;
    {
        std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
        loadFirmwareLocked(firmwarePath, arenaName, qemuBinaryOverride, debug, deferred, identity);
    }
    for (DeferredSchedulerCall& call : deferred) call();
}

void McuComponent::loadFirmwareLocked(const std::filesystem::path& firmwarePath, const std::string& arenaName,
                                       const std::string& qemuBinaryOverride, McuDebugOptions debug,
                                       std::vector<DeferredSchedulerCall>& deferred,
                                       RuntimeLaunchIdentity identity) {
    if(m_checkedRuntime)throw std::runtime_error("checked MCU runtime cannot be reloaded or switched in this execution");
    ++m_loadFirmwareCallCount;
    m_lastFirmwarePath = firmwarePath;
    m_lastArenaName = arenaName;
    m_lastQemuBinaryOverride = qemuBinaryOverride;
    m_lastDebugOptions = debug;

    if (m_controller.isRunning() || m_controller.arenaBridge().isOpen()) stopFirmware();
    resetModulesAndWakeups();
    // Outro firmware: o que a execucao anterior mandou pela UART e ninguem leu fica para tras.
    for (UartTapReceiver& r : m_uartTapReceivers) r.pending.clear();
    for (const std::unique_ptr<QemuModule>& m : m_modules) {
        uint8_t byte = 0;
        while (m->drainWireTapByte(byte)) {}
        while (m->drainMonitorByte(true, byte)) {}
        while (m->drainMonitorByte(false, byte)) {}
    }

    // McuController::start() jÃ¡ cobre a sequÃªncia "Core cria a arena antes de o QEMU poder
    // anexÃ¡-la, depois inicia o processo" (mesmo cÃ³digo exercitado por McuControllerRealQemuTest
    // contra o binÃ¡rio QEMU de verdade) -- ver comentÃ¡rio do membro m_controller no .hpp.
    m_gdbPort = debug.gdbPort;
    m_syntheticArenaForTesting = false;
    // Achado 2026-07-22 (session_restart_stress_test intermitente sob carga): latestVirtualTimeNs()
    // rastreia o MAIOR simuTimePs jÃ¡ visto (compare_exchange que nunca retrocede, ver seu
    // doc-comment no .hpp) -- sem este reset, um firmware recarregado (novo processo QEMU, relÃ³gio
    // -icount prÃ³prio recomeÃ§ando perto de 0) nunca conseguia AVANÃ‡AR esse indicador atÃ© seu
    // simuTimePs cru ultrapassar organicamente o pico deixado pela sessÃ£o ANTERIOR, deixando o
    // indicador de "MCU real-time %" (SimulationSession::firstMcuVirtualTimeNs) preso num valor
    // antigo e cada vez mais desonesto por vÃ¡rios ciclos de Stop->Run.
    //
    // Achado 2026-07-23: zera ANTES de setar a nova origem (ordem invertida em relaÃ§Ã£o a antes) --
    // pacingPositionNs() lÃª os dois campos cross-thread, sem lock. Se um leitor pegar a transiÃ§Ã£o
    // no meio nesta ordem, o pior caso Ã© combinar a origem VELHA com virtualTimePs ZERADO, dando uma
    // posiÃ§Ã£o um pouco ATRASADA (efeito: espera um instante a mais, inofensivo). Na ordem antiga
    // (origem primeiro), o pior caso combinava a origem NOVA com o simuTimePs VELHO da sessÃ£o
    // anterior, dando uma posiÃ§Ã£o espÃºria no FUTURO (efeito: deixaria o elÃ©trico correr Ã  frente
    // indevidamente, ainda que sÃ³ por uma janela curta).
    m_latestVirtualTimePs.store(0, std::memory_order_relaxed);
    m_latestVnextBVirtualTimeNs.store(0, std::memory_order_relaxed);
    // R3c: a heartbeat tick from the PREVIOUS generation must never be mistaken for the new
    // session's progress -- reset alongside the other virtual-time fields, at the same reload
    // point, before the new attachment's own watermark starts publishing from ~0.
    m_vnextBHeartbeatWatermarkNs.store(0, std::memory_order_relaxed);
    m_vnextI2cCompletionCount.store(0, std::memory_order_relaxed);
    m_vnextI2cSubmissionCount.store(0, std::memory_order_relaxed);
    m_nextPendingEventNs.store(0, std::memory_order_relaxed);
    m_qemuTimeOriginNs.store(m_scheduler.nowNs(), std::memory_order_relaxed);
    m_legacyOriginAnchored = false; // presa de novo no primeiro despacho (anchorLegacyEventTimeLocked)
    bindPollDoorbellLocked(arenaName);
    m_controller.start(firmwarePath, arenaName, qemuBinaryOverride, debug, identity,
                       [this] {
                           if (lockstepTraceEnabled()) {
                               uint64_t expected = 0;
                               g_lockstepTrace.wakeNs.compare_exchange_strong(expected, steadyNowNs());
                           }
                           if (m_controller.lockstep()) {
                               if (const auto safeNs = m_controller.vnextBAttachment().lockstepSafeTimeNs();
                                   safeNs && qemu::advanceMonotonicNs(m_lockstepPrefetchNs, *safeNs))
                                   m_scheduler.notifyAdvanceLimitChanged();
                               // A worker passa pelas filas (serviceArtifact) antes de decidir ate' onde vai.
                               if (m_scheduler.isRunning()) {
                                   m_scheduler.notifyArtifactNews(m_i2cEarly.load(std::memory_order_relaxed));
                                   return;
                               }
                           }
                           m_scheduler.markDirty(m_componentIndex);
                           lasecsimul::simulation::diag::ProvenanceTracker::instance().recordDirty(
                               lasecsimul::simulation::diag::DirtyOrigin::ExternalMarkDirty,
                               m_componentIndex, m_scheduler.nowNsUnlocked());
                       },
                       // Achado 2026-12-12: abrir o QEMU leva ~0,2 s, e com a simulacao ja' rodando o Core
                       // avanca nesse meio tempo (dezenas de segundos sem limite de velocidade). Com a
                       // origem tomada antes disso o guest nascia atrasado e a simulacao parava ate' ele
                       // alcancar. O chip liga agora: a origem e' este instante.
                       [this] { m_qemuTimeOriginNs.store(m_scheduler.nowNs(), std::memory_order_relaxed); });
    diag::trace(diag::ConsumerTraceEvent::ArenaBind, identity.sessionExecutionId, 0, 0,
                identity.launchGeneration);
    // AnexaÃ§Ã£o VNEXT_B nova = snapshot novo e zerado: republica o nÃ­vel atual das entradas (ex.:
    // botÃ£o jÃ¡ em 5 V desde t=0 nunca gera borda depois da carga do firmware).
    m_vnextBGpioInPublished = false;
    m_vnextBNotifiedGpioInValid = {};
    m_guestInputsFresh = false;
    m_feedAllPins = true;
    m_guestInputFlags = 0;
    m_isolatedRefresh.forget();
    cutWiresLocked(/*everything=*/true);
    m_changeAwaitingStamp = false;
    m_changeAwaitingSettle.store(false, std::memory_order_relaxed);
    m_vnextBI2c = {};
    m_coreGuestEvents.clear();
    m_lockstepObservedSyncSeq.store(0, std::memory_order_relaxed);
    m_lockstepPrefetchNs.store(0, std::memory_order_relaxed);
    m_artifactActivity = UINT64_MAX;
    m_i2cAcceptance = {};
    m_i2cEarly.store(false, std::memory_order_relaxed);
    m_lockstepPublishedSeq = 0;
    m_lockstepPublishedTimeNs = UINT64_MAX;
    m_lockstepPublishedHorizonNs = UINT64_MAX;
    m_lockstepIssuedUntilNs.store(0,std::memory_order_release);
    m_lockstepPublishedInputHorizonNs = UINT64_MAX;
    m_lockstepPublishedAnalogHorizonNs = UINT64_MAX;
    m_analogHoldsUntilNs = UINT64_MAX;
    m_lockstepSatisfiedSeq = UINT64_MAX;
    m_lockstepSignaledHorizonNs = 0;
    m_lockstepReportAskedNs = 0;
    publishVnextBGpioInputsLocked();
    if (!m_controller.vnextBActive()) {
        startPolling(&deferred);
    }
    deferred.push_back({&m_scheduler, nullptr, 0, 0, {}, m_componentIndex});
}

void McuComponent::stopFirmware() {
    const uint64_t traceExecId = m_controller.runtimeIdentity().sessionExecutionId;
    diag::trace(diag::ConsumerTraceEvent::ArenaUnbind, traceExecId, 0, 0);
    // O callback pode estar aguardando o QEMU publicar o prÃ³ximo timestamp segurando apenas este
    // mutex de lifetime. Sinalize primeiro para que ele saia; sÃ³ entÃ£o serialize o teardown.
    stopPolling();
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    if(m_checkedRuntime) {
        const int status=m_checkedRuntime->stop();
        if(status)throw std::runtime_error("checked MCU owner teardown failed: "+std::to_string(status));
    }
    m_controller.stop();
}

bool McuComponent::firmwareRunning() const {
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    return (m_checkedRuntime && m_checkedRuntime->running()) || m_controller.isRunning();
}

std::string McuComponent::qemuLogs() const {
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    return m_checkedRuntime?m_checkedRuntime->logs():m_controller.qemuLogs();
}

void McuComponent::openSyntheticArenaForTesting(const std::string& arenaName) {
    // Mesma ressalva de loadFirmware(): pode ser chamado de uma thread de teste diferente da do
    // Scheduler enquanto ele jÃ¡ estÃ¡ rodando (ver McuComponentLivePollThreadTest.cpp) -- nÃ£o pode
    // chamar o Scheduler direto segurando m_callbackState->mutex.
    std::vector<DeferredSchedulerCall> deferred;
    {
        std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
        m_syntheticArenaForTesting = true;
        // Ordem invertida (zera primeiro, seta origem depois) -- ver comentÃ¡rio em loadFirmwareLocked().
        m_latestVirtualTimePs.store(0, std::memory_order_relaxed);
        m_latestVnextBVirtualTimeNs.store(0, std::memory_order_relaxed);
        m_vnextBHeartbeatWatermarkNs.store(0, std::memory_order_relaxed);
        m_nextPendingEventNs.store(0, std::memory_order_relaxed);
        m_qemuTimeOriginNs.store(m_scheduler.nowNs(), std::memory_order_relaxed);
        m_changeAwaitingStamp = false;
        m_changeAwaitingSettle.store(false, std::memory_order_relaxed);
        bindPollDoorbellLocked(arenaName);
        m_controller.arenaBridge().open(qemu::QemuArenaOpenOptions{arenaName, true});
        startPolling(&deferred);
    }
    for (DeferredSchedulerCall& call : deferred) call();
}

void McuComponent::ringPollDoorbellForTesting() {
    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    if (m_callbackState->doorbell != qemu::kNoHostEvent && !qemu::signalHostEvent(m_callbackState->doorbell)) {
        throw std::runtime_error("failed to signal MCU poll doorbell in test");
    }
}

void McuComponent::dumpConsumerTraceForTesting() { diag::dump(stderr, /*maxEntries=*/50); }
void McuComponent::dumpConsumerTraceToFileForTesting() { diag::dumpToFile(); }
void McuComponent::resetPerCycleWatchesForTesting() { diag::resetPerCycleWatchesForTesting(); }
void McuComponent::printAddressWatchSummaryForTesting(int cycle) { diag::printAddressWatchSummary(cycle); }
uint64_t McuComponent::peekAndResetMaxQueueOccupancyForTesting() {
    if (!diag::traceEnabled()) return 0;
    diag::PressureState& ps = diag::pressureState();
    return ps.maxOccupancy.exchange(0, std::memory_order_relaxed);
}

void McuComponent::socDigitalResetLocked(uint64_t address, uint64_t value, uint64_t nowNs) {
    // Reset do digital pedido pelo QEMU: o adaptador sabe o que e' digital (reinicia) e o que e' do dominio do
    // RTC (fica), e o recebe no endereco com o valor que o QEMU mandou (o ESP: bit 1, a entrada num sono profundo);
    // aqui so' caem os despertares ja' agendados. Sem modulo no endereco (um adaptador mais antigo), todo modulo
    // volta ao reset.
    QemuModule* module = findModule(address);
    if (!module) {
        resetModulesAndWakeups();
        return;
    }
    module->writeRegisterAt(address, value ? value : 1, nowNs);
    cutWiresLocked();
    m_guestInputsFresh = false;
    m_feedAllPins = true;
    for (size_t i = 0; i < m_modules.size(); ++i) {
        m_moduleWakeups[i].forget();
        m_moduleHardWakeups[i].forget();
    }
    m_wakeupsEpoch.reset();
}

void McuComponent::resetModulesAndWakeups() {
    // Os bytes que os receptores UART ainda nao leram ja' sairam no fio: um reset do chip (do guest, do
    // pino EN) nao os desfaz -- so' carregar outro firmware (loadFirmwareLocked) os descarta.
    for (const std::unique_ptr<QemuModule>& m : m_modules) m->reset();
    cutWiresLocked();
    m_guestInputsFresh = false;
    m_feedAllPins = true;
    for (size_t i = 0; i < m_modules.size(); ++i) {
        m_moduleWakeups[i].forget(); // o que ja' estava agendado antes do reset nao vale mais (ver take())
        m_moduleHardWakeups[i].forget();
    }
    m_wakeupsEpoch.reset();
}

void McuComponent::stampResetPin(MnaMatrixView& matrix, const Pin& pin) {
    // ModuleKind::Reset (ex: EN do ESP32) nunca tem QemuModule -- Ã© linha de controle de
    // hardware, nÃ£o registrador. Sem fio externo, fica puxado pra ALTO por um pull-up DEDICADO
    // (`kWeakPullConductance`, 100kÎ©, idÃªntico a `Esp32Pin::m_pullAdmit`/`setPullup(1e5)` do
    // SimulIDE real) -- NUNCA o `kFloatingConductance` genÃ©rico de GPIO (que puxa fraco pra terra,
    // sentido oposto, e Ã© 100x mais fraco): "sem ligaÃ§Ã£o" aqui tem que significar "nÃ£o resetado",
    // com forÃ§a elÃ©trica de pull-up de verdade, nÃ£o um resÃ­duo de "flutuando" emprestado de outro
    // tipo de pino. Um circuito real (botÃ£o + pull-up externo, igual ao EN real do DevKit) com
    // condutÃ¢ncia ainda mais forte domina e decide o nÃ­vel de verdade quando presente.
    //
    // SÃ³ modelagem ELÃ‰TRICA aqui -- a detecÃ§Ã£o de borda (reset/reload) mora em `onEvent()`, que sÃ³
    // Ã© chamado pelo framework depois do solver convergir E numa transiÃ§Ã£o REAL de nÃ­vel (ver
    // comentÃ¡rio de `onEvent()` no .hpp). `stamp()` roda vÃ¡rias vezes por rodada de convergÃªncia do
    // Newton (uma vez por iteraÃ§Ã£o atÃ© o dirty-set esvaziar); ler `matrix.getNodeVoltage(pin)` AQUI
    // e comparar contra o estado anterior seria repetir o bug de cold-start jÃ¡ corrigido (a leitura
    // de uma iteraÃ§Ã£o intermediÃ¡ria, ainda nÃ£o convergida, sendo tratada como uma borda real).
    matrix.addConductanceToGround(pin, kWeakPullConductance);
    matrix.addCurrentToGround(pin, kDriveHighVolts * kWeakPullConductance);
}

void McuComponent::onEvent(const ComponentEvent& event) {
    if (event.tag != kPinChangeEventTag) return;
    const std::span<const PinMapping> mappings = m_adapter->pinMap();
    if (event.a >= mappings.size()) return;

    std::lock_guard<std::recursive_mutex> lock(m_callbackState->mutex);
    const bool levelHigh = event.b != 0;
    const PinMapping& mapping = mappings[event.a];
    // Os outros pinos recebem a tensao do no' de applyNodeVoltages(), tambem os que o chip dirige: digitalRead()
    // de uma saida le o pad, nao o latch GPIO_OUT.
    if (mapping.moduleKind != ModuleKind::Reset) return;
    m_resetPinHigh = levelHigh;

    if (m_guestInterface.reset_pin_address != 0) {
        // Um pino de reset que nao corta a energia (o NRST): o modelo do chip faz o reset, e o aviso dele leva os pads
        // ao estado de reset. Sem emulador nao ha' chip a segurar.
        if (!m_controller.vnextBActive()) return;
        m_coreGuestEvents.push_back({m_guestInterface.reset_pin_address, levelHigh ? 0u : 1u, LSDN_GUEST_EVENT_REGISTER, 0});
        deliverGuestEventsLocked();
        return;
    }
    if (!levelHigh) {
        // Borda de descida CONFIRMADA (o framework sÃ³ chama onEvent numa transiÃ§Ã£o real, com a
        // tensÃ£o jÃ¡ convergida -- ver `SimulationSession::settleStep()`, passo 3b): EN/RST ativo
        // (baixo) -- mantÃ©m o chip parado enquanto durar, igual a hardware real (CHIP_PU
        // desasserta, CPU nÃ£o roda). stopFirmware()/loadFirmware() chamam Scheduler::markDirty
        // (toma m_mutex) -- nunca direto de dentro de onEvent()/stamp() (deadlock, `onEvent()` Ã©
        // chamado com o m_mutex do Scheduler jÃ¡ travado por `Scheduler::runUntil()`, ver doc de
        // scheduleEventUnlocked em Scheduler.hpp), por isso agendado.
        const std::weak_ptr<CallbackState> weakState = m_callbackState;
        m_scheduler.scheduleEventUnlocked(0, [weakState] {
            const std::shared_ptr<CallbackState> state = weakState.lock();
            if (!state) return;
            // Achado 2026-07-21 (ver doc-comment de DeferredSchedulerCall no .hpp): este callback
            // jÃ¡ roda com `state->mutex` travado por TODA a duraÃ§Ã£o do bloco abaixo -- markDirty()
            // sÃ³ pode disparar DEPOIS que `innerLock` solta de vez, senÃ£o inverte a ordem de lock
            // contra qualquer chamador concorrente que segure Scheduler::m_mutex primeiro (ex:
            // componentHealth() via Scheduler::trySynchronized() -> McuComponent::health()).
            simulation::Scheduler* scheduler = nullptr;
            uint32_t componentIndex = 0;
            {
                std::lock_guard<std::recursive_mutex> innerLock(state->mutex);
                McuComponent* self = state->owner;
                if (!self) return;
                self->resetModulesAndWakeups();
                self->stopFirmware(); // nÃ£o toca o Scheduler (sÃ³ m_controller.stop()) -- seguro aninhado.
                scheduler = &self->m_scheduler;
                componentIndex = self->m_componentIndex;
            }
            scheduler->markDirty(componentIndex);
        });
    } else if (!firmwareRunning() && !m_lastFirmwarePath.empty()) {
        // Borda de subida: EN/RST liberado -- reinicia o firmware do zero (mesmo path/arena do
        // loadFirmware() anterior), igual a hardware real (CPU reinicia do vetor de boot). SÃ“
        // quando o firmware NÃƒO estÃ¡ rodando (`!firmwareRunning()`) -- sem essa guarda, a 1Âª borda
        // de subida natural (`m_previousNodeVoltages` do framework comeÃ§a em 0V pra QUALQUER nÃ³
        // recÃ©m-criado, entÃ£o a tensÃ£o real ~3.3V do prÃ³prio `loadFirmware()` que acabou de rodar
        // JÃ conta como "subida") disparava um reload IMEDIATO logo depois de todo `loadFirmware()`
        // legÃ­timo -- matava o processo QEMU recÃ©m-iniciado antes do firmware rodar qualquer coisa
        // (achado 2026-07-17: usuÃ¡rio reportou "nem o pulso eu detecto mais" depois da correÃ§Ã£o do
        // reset fantasma -- o reset fantasma tinha virado um reload fantasma). Sem firmware
        // carregado ainda (`m_lastFirmwarePath` vazio, ex: 1Âª borda de subida do pull-up no boot
        // antes de qualquer `loadFirmware()`), nÃ£o hÃ¡ o que recarregar de qualquer forma.
        const std::filesystem::path firmwarePath = m_lastFirmwarePath;
        const std::string arenaName = m_lastArenaName;
        const std::string qemuOverride = m_lastQemuBinaryOverride;
        const McuDebugOptions debug = m_lastDebugOptions;
        const std::weak_ptr<CallbackState> weakState = m_callbackState;
        m_scheduler.scheduleEventUnlocked(0, [weakState, firmwarePath, arenaName, qemuOverride, debug] {
            const std::shared_ptr<CallbackState> state = weakState.lock();
            if (!state) return;
            // Chama loadFirmwareLocked() (nÃ£o o loadFirmware() pÃºblico) de propÃ³sito: este
            // callback jÃ¡ segura `state->mutex` (reentrante) pela duraÃ§Ã£o do bloco -- disparar as
            // chamadas ao Scheduler sÃ³ depois que ELE solta de vez, mesma razÃ£o do ramo de descida
            // acima (ver doc-comment de DeferredSchedulerCall no .hpp).
            std::vector<DeferredSchedulerCall> deferred;
            {
                std::lock_guard<std::recursive_mutex> innerLock(state->mutex);
                McuComponent* self = state->owner;
                if (!self) return;
                self->stopPolling();
                self->loadFirmwareLocked(firmwarePath, arenaName, qemuOverride, debug, deferred);
            }
            for (DeferredSchedulerCall& call : deferred) call();
        });
    }
}

} // namespace lasecsimul::mcu
