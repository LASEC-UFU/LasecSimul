#include "Scheduler.hpp"
#include "mcu/ConsumerTrace.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <utility>
#include <cstdio>
#include <cstring>
#include <thread>
#if defined(_MSC_VER) || defined(__x86_64__) || defined(__i386__)
#include <immintrin.h>
#endif
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace lasecsimul::simulation {

namespace {

void hostCpuRelax() {
#if defined(_MSC_VER) || defined(__x86_64__) || defined(__i386__)
    _mm_pause();
#else
    std::this_thread::yield();
#endif
}

// LQEMU P1 (docs/85, etapa 3): girar só com núcleos sobrando. Num computador cheio, quem gira tira o núcleo de outra sessão
// (thin clients) ou do próprio lado por quem espera (um PC com poucos núcleos). Olha o quanto da máquina ficou ocioso a cada
// 100 ms; girar pede dois núcleos ociosos (o QEMU também gira). LASECSIMUL_SPIN_SPARE=0: como antes, com qualquer carga.
bool hostHasSpareCores() {
    static const bool enabled = [] {
        const char* text = std::getenv("LASECSIMUL_SPIN_SPARE");
        return !(text && std::strcmp(text, "0") == 0);
    }();
    if (!enabled) return true;
    static std::chrono::steady_clock::time_point next;
    static bool spare = true;
    static uint64_t lastIdle = 0, lastTotal = 0;
    const auto now = std::chrono::steady_clock::now();
    if (now < next) return spare;
    next = now + std::chrono::milliseconds(100);
    uint64_t idle = 0, total = 0;
#ifdef _WIN32
    FILETIME fi, fk, fu;
    if (!GetSystemTimes(&fi, &fk, &fu)) return spare;
    const auto join = [](const FILETIME& f) { return (static_cast<uint64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
    idle = join(fi);
    total = join(fk) + join(fu); // o tempo de núcleo do sistema já inclui o ocioso
#else
    std::FILE* f = std::fopen("/proc/stat", "r");
    unsigned long long v[8] = {};
    if (!f) return spare;
    const int n = std::fscanf(f, "cpu %llu %llu %llu %llu %llu %llu %llu %llu", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]);
    std::fclose(f);
    if (n < 4) return spare;
    idle = v[3] + (n > 4 ? v[4] : 0);
    for (int i = 0; i < n; ++i) total += v[i];
#endif
    if (lastTotal && total > lastTotal) {
        const double idleCores = static_cast<double>(idle - lastIdle) / static_cast<double>(total - lastTotal) *
                                 std::max(1u, std::thread::hardware_concurrency());
        spare = idleCores >= 2.0;
    }
    lastIdle = idle;
    lastTotal = total;
    return spare;
}

} // namespace

void Scheduler::pushEventLocked(uint64_t timeNs, uint32_t componentIndex, EventCallback callback, LockstepSync sync,
                                bool markComponentDirty,EventQueue::Origin origin) {
    m_events.push(timeNs, componentIndex, std::move(callback), sync == LockstepSync::Hard,
                  sync == LockstepSync::Quiet,markComponentDirty,origin);
    publishQueueLocked();
}

void Scheduler::scheduleAt(uint64_t timeNs, EventCallback callback, LockstepSync sync) {
    EventIngressGuard ingress(m_pendingEventIngress);
    const auto ownerLease=m_inputDomain.ownerLeaseDeadline();
    if(!ownerLease)m_inputDomain.revokeLeases();
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if(ownerLease && timeNs>*ownerLease)throw std::logic_error("owner event exceeds accepted execution lease");
        pushEventLocked(timeNs,kNoComponent,std::move(callback),sync,false,EventQueue::Origin::ScheduleAt);
    }
    signalWorkAvailable();
    interruptSpeculation();
}

void Scheduler::scheduleAtFromComponent(uint64_t timeNs,uint32_t sourceComponentIndex,EventCallback callback,LockstepSync sync) {
    EventIngressGuard ingress(m_pendingEventIngress);
    const auto ownerLease=m_inputDomain.ownerLeaseDeadline();
    if(!ownerLease)m_inputDomain.revokeLeases();
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if(ownerLease && timeNs>*ownerLease)throw std::logic_error("owner event exceeds accepted execution lease");
        pushEventLocked(timeNs,sourceComponentIndex,std::move(callback),sync,false,EventQueue::Origin::ComponentCallback);
    }
    signalWorkAvailable();
    interruptSpeculation();
}

void Scheduler::scheduleAtInWindow(const InputDomain::Lease& lease,uint64_t timeNs,EventCallback callback,LockstepSync sync) {
    if((!isCurrentThreadWorker() && m_settledCallbackOwner!=std::this_thread::get_id()) ||
       !lease.ownedByCurrentThread() || timeNs>lease.deadlineNs())
        throw std::logic_error("owner event exceeds accepted execution lease");
    EventIngressGuard ingress(m_pendingEventIngress);
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        pushEventLocked(timeNs,kNoComponent,std::move(callback),sync,false,EventQueue::Origin::ScheduleAtInWindow);
    }
    signalWorkAvailable();
    interruptSpeculation();
}

void Scheduler::scheduleAtInWindowFromComponent(const InputDomain::Lease& lease,uint64_t timeNs,
                                                uint32_t sourceComponentIndex,EventCallback callback,LockstepSync sync) {
    if((!isCurrentThreadWorker() && m_settledCallbackOwner!=std::this_thread::get_id()) ||
       !lease.ownedByCurrentThread() || timeNs>lease.deadlineNs())
        throw std::logic_error("owner event exceeds accepted execution lease");
    EventIngressGuard ingress(m_pendingEventIngress);
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        pushEventLocked(timeNs,sourceComponentIndex,std::move(callback),sync,false,EventQueue::Origin::ComponentCallback);
    }
    signalWorkAvailable();
    interruptSpeculation();
}

void Scheduler::scheduleAt(uint64_t timeNs, uint32_t componentIndex, LockstepSync sync) {
    EventIngressGuard ingress(m_pendingEventIngress);
    const auto ownerLease=m_inputDomain.ownerLeaseDeadline();
    if(!ownerLease)m_inputDomain.revokeLeases();
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if(ownerLease && timeNs>*ownerLease)throw std::logic_error("owner event exceeds accepted execution lease");
        pushEventLocked(timeNs, componentIndex, {}, sync,true,EventQueue::Origin::Component);
    }
    signalWorkAvailable();
    interruptSpeculation();
}

void Scheduler::scheduleEvent(uint64_t delayNs, uint32_t componentIndex, LockstepSync sync) {
    EventIngressGuard ingress(m_pendingEventIngress);
    const auto ownerLease=m_inputDomain.ownerLeaseDeadline();
    if(!ownerLease)m_inputDomain.revokeLeases();
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const uint64_t timeNs=m_nowNs+delayNs;
        if(ownerLease && timeNs>*ownerLease)throw std::logic_error("owner event exceeds accepted execution lease");
        pushEventLocked(timeNs, componentIndex, {}, sync,true,EventQueue::Origin::Component);
    }
    signalWorkAvailable();
    interruptSpeculation();
}

void Scheduler::scheduleEvent(uint64_t delayNs, EventCallback callback, LockstepSync sync) {
    EventIngressGuard ingress(m_pendingEventIngress);
    const auto ownerLease=m_inputDomain.ownerLeaseDeadline();
    if(!ownerLease)m_inputDomain.revokeLeases();
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const uint64_t timeNs=m_nowNs+delayNs;
        if(ownerLease && timeNs>*ownerLease)throw std::logic_error("owner event exceeds accepted execution lease");
        pushEventLocked(timeNs, kNoComponent, std::move(callback), sync,false,EventQueue::Origin::ScheduleEvent);
    }
    signalWorkAvailable();
    interruptSpeculation();
}

size_t Scheduler::pendingEventCount() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_events.size();
}

bool Scheduler::dirty(uint32_t componentIndex) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_dirty.contains(componentIndex)) return true;
    std::lock_guard<std::mutex> pendingLock(m_pendingDirtyMutex);
    return m_pendingDirty.contains(componentIndex);
}

size_t Scheduler::dirtyCount() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::lock_guard<std::mutex> pendingLock(m_pendingDirtyMutex);
    size_t count = m_dirty.size();
    for (uint32_t componentIndex : m_pendingDirty.dense()) {
        if (!m_dirty.contains(componentIndex)) ++count;
    }
    return count;
}

bool Scheduler::mergePendingDirtyLocked() {
    if (!m_hasPendingDirty.load(std::memory_order_acquire)) return false;
    std::lock_guard<std::mutex> pendingLock(m_pendingDirtyMutex);
    bool inserted = false;
    for (uint32_t componentIndex : m_pendingDirty.dense()) {
        inserted = m_dirty.insert(componentIndex) || inserted;
    }
    m_pendingDirty.clear();
    m_hasPendingDirty.store(false, std::memory_order_release);
    return inserted;
}

bool Scheduler::settleUntilStableLocked(std::unique_lock<std::mutex>& lock) {
    // Drena a fila de comandos externa (ver CommandDrainFn) ANTES do laço de settle -- cobre o caso
    // "chegou um comando, o circuito já estava quieto" (dirty vazio, senão nunca entraria no laço
    // abaixo pra dar outra chance). Mesmo raciocínio de `m_stopRequested`/`m_paused` logo abaixo:
    // drenar de novo A CADA iteração cobre o caso patológico de um settle que nunca converge (ver
    // doc-comment de `m_stopRequested`) -- sem isso, um comando enfileirado enquanto um circuito
    // oscila sem parar ficaria esperando pra sempre, exatamente a classe de bug que motivou este
    // redesign (ver .claude/plans/idempotent-floating-cat.md).
    mergePendingDirtyLocked();
    if (m_commandDrain) m_commandDrain();
    const bool profile = m_profilingEnabled.load(std::memory_order_relaxed);
    const auto profileStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    // m_nowNs no INÍCIO deste settle -- ver .spec 32.5.19. settleUntilStableLocked() em si nunca
    // avança m_nowNs (isso é papel de processNextEventLocked()), então este valor já representa
    // o instante da timeline em que a chamada toda ocorreu, não só seu começo.
    const uint64_t profileStartNowNs = profile ? m_nowNs : 0;
    bool hadWork = false;
    const size_t maxIter = m_maxNonLinearIterations.load(std::memory_order_relaxed);
    size_t iter = 0;
    while (!m_dirty.empty()) {
        if (maxIter > 0 && iter >= maxIter) break;
        // SimulIDE also checks its state inside solveCircuit(), not only in the outer loop.
        if (m_stopRequested.load(std::memory_order_acquire) ||
            m_paused.load(std::memory_order_acquire)) break;
        if (m_commandDrain) m_commandDrain();
        ++iter;
        if (profile) m_settleIterations.fetch_add(1, std::memory_order_relaxed);
        hadWork = true;
        if (!m_settleStep) break;
        const bool settleRequestedAnotherIteration = m_settleStep();
        // Uma thread de poll pode publicar dirty enquanto m_settleStep() executa. Incorpore antes
        // de decidir que o circuito convergiu: uma única iteração lenta não pode nem bloquear o
        // produtor nem fazer seu trabalho recém-publicado esperar pelo próximo ciclo de tempo.
        mergePendingDirtyLocked();
        if (!settleRequestedAnotherIteration && m_dirty.empty()) break;
        // Achado 2026-07-27 (.spec 32.5.19/32.5.20, bateria correlacionada de 200 ciclos): segurar
        // m_mutex pelo laço inteiro (até 20 iterações, cada uma podendo custar dezenas de ms num
        // circuito complexo -- 100-700ms observados na prática) bloqueia QUALQUER outra thread que
        // precise dele, inclusive a thread de poll do MCU tentando markDirty() ao consumir a fila da
        // arena -- que por sua vez para de drenar, fazendo o lado QEMU bloquear em
        // waitForQueueDrain()/waitForSynch() pela MESMA duração. Se isso coincidir com uma seção
        // crítica do firmware guest (interrupções desabilitadas, ex. leitura de ADC via
        // adc_oneshot_read()), o Interrupt Watchdog do TIMER_GROUP1 pode genuinamente estourar --
        // mecanismo completo documentado no .spec. Soltar e reobter o mutex aqui, uma vez por
        // iteração (só quando o laço vai continuar, nunca no caminho já convergido), dá a threads
        // bloqueadas nele uma chance real de progredir entre iterações, sem mudar a ordem dos
        // eventos, a lógica de convergência, ou o protocolo Core↔QEMU -- settleUntilStableLocked()
        // ainda entrega exatamente o mesmo resultado final, só não monopoliza o mutex pra chegar lá.
        lock.unlock();
        lock.lock();
        mergePendingDirtyLocked();
    }
    mergePendingDirtyLocked();
    m_lastSettleConverged = m_dirty.empty();
    if (profile) {
        const auto elapsed = std::chrono::steady_clock::now() - profileStart;
        const uint64_t elapsedNs =
            static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count());
        m_settleNanoseconds.fetch_add(elapsedNs, std::memory_order_relaxed);
        // Diagnostico .spec 32.5.18 -- rastreia a chamada individual mais longa (nao so a soma),
        // pra testar a hipotese de que uma UNICA chamada de settle segurando m_mutex por muito
        // tempo (circuito lento pra convergir) e o que causa os saltos de ~0,7-1,1s de tempo
        // virtual observados do lado QEMU antes do watchdog do TIMER_GROUP1 expirar genuinamente.
        uint64_t previousMax = m_maxSettleNanoseconds.load(std::memory_order_relaxed);
        while (elapsedNs > previousMax &&
               !m_maxSettleNanoseconds.compare_exchange_weak(
                   previousMax, elapsedNs, std::memory_order_relaxed)) {
        }
        if (elapsedNs >= previousMax) {
            m_maxSettleAtNowNs.store(profileStartNowNs, std::memory_order_relaxed);
        }
    }
    return hadWork;
}

struct Scheduler::SpeculationInterrupt {
    explicit SpeculationInterrupt(std::function<void()> call)
        : owner(std::this_thread::get_id()),callback(std::move(call)) {}
    const std::thread::id owner;
    const std::function<void()> callback;
    std::mutex mutex;
    bool active = true;
    std::atomic<bool> invoked{false};
    std::atomic<bool> failed{false};
};

void Scheduler::interruptSpeculation() {
    if (!m_speculationInterruptArmed.load(std::memory_order_acquire)) return;
    std::shared_ptr<SpeculationInterrupt> interrupt;
    {
        std::lock_guard lock(m_mutex);
        interrupt = m_speculationInterrupt;
    }
    invokeSpeculationInterrupt(interrupt);
}

void Scheduler::invokeSpeculationInterrupt(const std::shared_ptr<SpeculationInterrupt>& interrupt) {
    if (!interrupt || interrupt->owner == std::this_thread::get_id() ||
        interrupt->invoked.exchange(true,std::memory_order_acq_rel)) return;
    std::lock_guard lock(interrupt->mutex);
    if (!interrupt->active) return;
    try { interrupt->callback(); }
    catch (...) { interrupt->failed.store(true,std::memory_order_release); }
}

uint64_t Scheduler::guardSpeculation(std::function<void()> rollback,std::function<void()> interrupt) {
    auto borrower = interrupt ? std::make_shared<SpeculationInterrupt>(std::move(interrupt)) : nullptr;
    std::lock_guard lock(m_mutex);
    if (!rollback || m_settledCallbackOwner != std::this_thread::get_id() ||
        m_speculationToken || m_speculationDraining)
        throw std::logic_error("speculation requires an exclusive settled callback");
    if (m_speculationSerial == UINT64_MAX)
        throw std::overflow_error("speculation token exhausted");
    if(m_prepareSpeculationInputs)m_prepareSpeculationInputs(m_nowNs);
    m_speculationRollback = std::move(rollback);
    m_speculationOwner = std::this_thread::get_id();
    m_speculationToken = ++m_speculationSerial;
    m_speculationQueueRevision = m_queueRevision;
    m_speculationWorkGeneration = m_workGeneration.load(std::memory_order_acquire);
    m_speculationAdvanceGeneration = m_advanceLimitGeneration.load(std::memory_order_acquire);
    m_speculationResetGeneration = m_resetGeneration.load(std::memory_order_acquire);
    m_speculationInputRevision = m_inputDomain.revision();
    m_speculationInputRequested = m_speculationInputClosed = false;
    m_speculationInputKinds = 0;
    m_speculationOpenedNs = m_nowNs;
    m_speculationDeadlineNs = UINT64_MAX;
    m_speculationChanges = 0;
    m_speculationPollIssued = false;
    m_speculationInterrupt = std::move(borrower);
    m_speculationInterruptArmed.store(bool(m_speculationInterrupt),std::memory_order_release);
    return m_speculationToken;
}

Scheduler::SpeculationFrontier Scheduler::speculationFrontier(uint64_t token,uint64_t requestedDeadlineNs) {
    std::lock_guard lock(m_mutex);
    if (!token || token != m_speculationToken || m_speculationDraining ||
        m_speculationOwner != std::this_thread::get_id())
        throw std::logic_error("speculation frontier requires its live owner token");
    if (requestedDeadlineNs < m_speculationOpenedNs)
        throw std::invalid_argument("speculation deadline precedes its origin");
    refreshSpeculationChangesLocked();
    m_speculationDeadlineNs = std::min({m_speculationDeadlineNs,requestedDeadlineNs,m_events.nextTimeNs()});
    return {m_speculationToken,m_speculationOpenedNs,m_speculationDeadlineNs,m_speculationChanges};
}

void Scheduler::cancelPublishedSpeculationPoll() noexcept {
    const auto flag = m_speculationPollState.load(std::memory_order_acquire);
    if (flag) flag->store(true,std::memory_order_release);
}

Scheduler::SpeculationPoll Scheduler::speculationPoll(uint64_t token) {
    std::lock_guard lock(m_mutex);
    if (!token || token != m_speculationToken || m_speculationDraining ||
        m_speculationOwner != std::this_thread::get_id())
        throw std::logic_error("speculation poll requires its live owner token");
    auto flag = m_speculationPollState.load(std::memory_order_acquire);
    if (!flag) {
        if (m_speculationPollIssued) throw std::logic_error("speculation poll was retired by rollback");
        flag = std::make_shared<std::atomic<bool>>(false);
        m_speculationPollState.store(flag,std::memory_order_release);
        m_inputDomain.attachTicket(flag);
        m_speculationPollIssued = true;
        m_speculationPollArmed.store(true,std::memory_order_release);
    }
    // Close the race between work arriving and lazy publication of the flag.
    refreshSpeculationChangesLocked();
    if (m_speculationChanges) flag->store(true,std::memory_order_release);
    return SpeculationPoll(std::move(flag));
}

void Scheduler::refreshSpeculationChangesLocked() {
    uint32_t changes = 0;
    if (m_queueRevision != m_speculationQueueRevision) changes |= SpeculationQueueChanged;
    if (m_workGeneration.load(std::memory_order_acquire) != m_speculationWorkGeneration)
        changes |= SpeculationWorkArrived;
    if (m_advanceLimitGeneration.load(std::memory_order_acquire) != m_speculationAdvanceGeneration)
        changes |= SpeculationAdvanceLimitChanged;
    if (m_queueRevision == UINT64_MAX) changes |= SpeculationRevisionExhausted;
    const auto inputRevision=m_inputDomain.revision();
    if(inputRevision!=m_speculationInputRevision || inputRevision==UINT64_MAX ||
       (m_speculationInputRequested && speculationInputKindsLocked()!=m_speculationInputKinds))
        changes |= SpeculationInputsChanged;
    if (m_speculationInterrupt) {
        if (m_speculationInterrupt->invoked.load(std::memory_order_acquire)) changes |= SpeculationInterruptRequested;
        if (m_speculationInterrupt->failed.load(std::memory_order_acquire)) changes |= SpeculationInterruptFailed;
    }
    {
        std::lock_guard pendingLock(m_pendingDirtyMutex);
        if (!m_dirty.empty() || !m_pendingDirty.empty()) changes |= SpeculationDirty;
    }
    if (m_paused.load(std::memory_order_acquire) || m_stopRequested.load(std::memory_order_acquire))
        changes |= SpeculationInterrupted;
    if (m_ownerTaskPending.load(std::memory_order_acquire)) changes |= SpeculationOwnerTaskPending;
    if (m_nowNs != m_speculationOpenedNs &&
        (!m_speculationDeferredCommit || m_nowNs > m_speculationDeferredNs))
        changes |= SpeculationTimeChanged;
    if (m_resetGeneration.load(std::memory_order_acquire) != m_speculationResetGeneration)
        changes |= SpeculationResetChanged;
    m_speculationChanges |= changes;
}

uint32_t Scheduler::speculationInputKindsLocked() const {
    using K=InputDomain::Kind;
    uint32_t kinds=InputDomain::bit(K::NativeCpu)|InputDomain::bit(K::BorrowedMemory);
    if(m_settleStep)kinds|=InputDomain::bit(K::Settle);
    if(m_beginTimeStep)kinds|=InputDomain::bit(K::StepBegin);
    if(m_commitTimeStep)kinds|=InputDomain::bit(K::StepCommit);
    if(m_acceptedInputs)kinds|=InputDomain::bit(K::AcceptedInputs);
    if(m_stableStep)kinds|=InputDomain::bit(K::StableStep);
    if(m_commandDrain || m_commandPending)kinds|=InputDomain::bit(K::Commands);
    if(m_advanceLimit || m_exactAdvanceLimit || m_consumerAdvanceLimit)kinds|=InputDomain::bit(K::AdvanceLimits);
    if(m_beforeExecutionPending.load(std::memory_order_acquire))kinds|=InputDomain::bit(K::BeforeExecution);
    if(m_beforeEvent)kinds|=InputDomain::bit(K::OtherInput);
    if(m_timeSettled)kinds|=InputDomain::bit(K::TimeSettled);
    // Rest runs only after runUntil has returned or while the worker is
    // paused. It publishes a stopped/paused snapshot and cannot alter an
    // interval while the Scheduler is advancing it, so it is not an input
    // producer for a future-time execution window.
    if(m_artifact.service || m_artifact.news || m_artifact.watch || m_artifact.urgent || m_artifact.drive)
        kinds|=InputDomain::bit(K::Artifact);
    if(m_flowControl)kinds|=InputDomain::bit(K::FlowControl);
    return kinds;
}

uint32_t Scheduler::executionInputKindsLocked() const {
    using K=InputDomain::Kind;
    // Lifecycle hooks execute only at Scheduler boundaries. The reservation is
    // already capped before the next step/event; requiring them to publish a
    // second interval made ordinary execution windows impossible to open.
    uint32_t kinds=InputDomain::bit(K::NativeCpu)|InputDomain::bit(K::BorrowedMemory);
    if(m_acceptedInputs)kinds|=InputDomain::bit(K::AcceptedInputs);
    if(m_commandDrain || m_commandPending)kinds|=InputDomain::bit(K::Commands);
    if(m_flowControl)kinds|=InputDomain::bit(K::FlowControl);
    return kinds;
}

Scheduler::SpeculationInputWindow Scheduler::speculationInputWindow(uint64_t token,uint64_t requestedDeadlineNs) {
    std::lock_guard lock(m_mutex);
    if(!token || token!=m_speculationToken || m_speculationDraining ||
       m_speculationOwner!=std::this_thread::get_id() || !m_speculationAccessReserved || !m_speculationPollIssued)
        throw std::logic_error("input window requires its reserved live owner fence");
    if(requestedDeadlineNs<m_speculationOpenedNs)throw std::invalid_argument("input deadline precedes its origin");
    const auto kinds=speculationInputKindsLocked();
    if(!m_speculationInputRequested)m_speculationInputKinds=kinds;
    m_speculationInputRequested=true;
    refreshSpeculationChangesLocked();
    m_speculationDeadlineNs=std::min({m_speculationDeadlineNs,requestedDeadlineNs,m_events.nextTimeNs()});
    auto inputs=m_inputDomain.sample(m_speculationOpenedNs,m_speculationDeadlineNs,kinds);
    const auto ticket=m_speculationPollState.load(std::memory_order_acquire);
    if(m_speculationChanges || !ticket || ticket->load(std::memory_order_acquire)){
        inputs.closed=false;inputs.deadlineNs=m_speculationOpenedNs;
    }
    m_speculationInputClosed=inputs.closed;
    m_speculationDeadlineNs=std::min(m_speculationDeadlineNs,inputs.deadlineNs);
    return {{token,m_speculationOpenedNs,m_speculationDeadlineNs,m_speculationChanges},inputs};
}

Scheduler::AcceptedExecutionWindow Scheduler::reserveExecutionWindow(uint64_t requestedDeadlineNs,std::function<void()> interrupt) {
    std::lock_guard lock(m_mutex);
    if(!isCurrentThreadWorker() && m_settledCallbackOwner!=std::this_thread::get_id())
        throw std::logic_error("accepted execution window requires Scheduler owner");
    AcceptedExecutionWindow result{};
    const uint64_t opened=m_nowNs;
    if(requestedDeadlineNs<=opened || m_paused.load(std::memory_order_acquire) ||
       m_stopRequested.load(std::memory_order_acquire) || m_ownerTaskPending.load(std::memory_order_acquire) ||
       m_beforeExecutionPending.load(std::memory_order_acquire) || m_hasPendingDirty.load(std::memory_order_acquire) ||
       !m_lastSettleConverged || !m_dirty.empty() || m_speculationToken ||
       m_pendingEventIngress.load(std::memory_order_acquire))return result;
    if(m_prepareSpeculationInputs)m_prepareSpeculationInputs(opened);
    const auto observedAdvance=m_advanceLimitGeneration.load(std::memory_order_acquire);
    const auto observedArtifact=m_artifactIngressGeneration.load(std::memory_order_acquire);
    if(m_flowControl && !m_flowControl())return result;

    uint32_t capReasons=0;
    uint64_t deadline=requestedDeadlineNs;
    const uint64_t queuedEvent=m_events.nextTimeNs();
    if(m_events.nextLoudTimeNs()<=requestedDeadlineNs){
        result.loudEventComponent=m_events.nextLoudComponentIndex();
        result.loudEventOrigin=m_events.nextLoudOrigin();
        result.loudEventIsTimer=m_events.nextLoudIsTimer();
        result.loudEventIsHard=m_events.nextLoudIsHard();
        result.loudEventAfterSettled=m_events.nextLoudAfterSettled();
    }
    if(queuedEvent<=deadline){
        if(queuedEvent<deadline)deadline=queuedEvent;
        capReasons|=WindowCapQueuedEvent;
        if(queuedEvent<m_events.nextLoudTimeNs())capReasons|=WindowCapQuietEvent;
    }
    if(m_runUntilActive && m_runUntilTargetNs<=deadline){
        if(m_runUntilTargetNs<deadline)deadline=m_runUntilTargetNs;
        capReasons|=WindowCapRunUntil;
    }
    const uint64_t maximumStep=m_maximumTimeStepNs.load(std::memory_order_relaxed);
    const uint64_t selectedStep=m_adaptiveTimeStep && m_currentTimeStepNs?std::min(maximumStep,m_currentTimeStepNs):maximumStep;
    if(selectedStep){
        const uint64_t stepDeadline=opened>UINT64_MAX-selectedStep?UINT64_MAX:opened+selectedStep;
        if(stepDeadline<=deadline){if(stepDeadline<deadline)deadline=stepDeadline;capReasons|=WindowCapMaximumStep;}
    }
    if(m_advanceLimit)if(const auto reference=m_advanceLimit()) {
        const uint64_t quantum=m_pacingQuantumNs.load(std::memory_order_relaxed);
        const uint64_t lead=std::clamp<uint64_t>(2*quantum,kMinAdvanceLeadNs,kMaxAdvanceLeadNs);
        const uint64_t limit=*reference>UINT64_MAX-lead?UINT64_MAX:*reference+lead;
        if(limit<=deadline){if(limit<deadline)deadline=limit;capReasons|=WindowCapPacingLimit;}
    }
    if(m_exactAdvanceLimit)if(const auto exact=m_exactAdvanceLimit()){
        if(*exact<=deadline){if(*exact<deadline)deadline=*exact;capReasons|=WindowCapExactLimit;}
    }
    if(m_consumerAdvanceLimit){
        const uint64_t limit=refreshConsumerAdvanceLimit();
        if(limit<=deadline){if(limit<deadline)deadline=limit;capReasons|=WindowCapConsumer;}
    }
    if(deadline<=opened)return result;
    auto window=m_inputDomain.reserve(opened,deadline,executionInputKindsLocked(),std::move(interrupt));
    result.openedNs=opened;result.deadlineNs=window.inputs.deadlineNs;result.inputs=window.inputs;
    result.capReasons=capReasons;
    if(window.inputs.deadlineNs<deadline)result.capReasons|=WindowCapProducer;
    result.lease=std::move(window.lease);
    if(!result.lease || m_pendingEventIngress.load(std::memory_order_acquire) ||
       m_paused.load(std::memory_order_acquire) || m_stopRequested.load(std::memory_order_acquire) ||
       m_ownerTaskPending.load(std::memory_order_acquire) || m_hasPendingDirty.load(std::memory_order_acquire) ||
       observedAdvance!=m_advanceLimitGeneration.load(std::memory_order_acquire) ||
       observedArtifact!=m_artifactIngressGeneration.load(std::memory_order_acquire)) {
        result.lease.close();result.inputs.closed=false;result.deadlineNs=opened;
    }
    return result;
}

void Scheduler::reserveSpeculationAccess(uint64_t token) {
    std::lock_guard lock(m_mutex);
    if (!token || token!=m_speculationToken || m_speculationDraining ||
        m_speculationOwner!=std::this_thread::get_id() || m_speculationAccessReserved)
        throw std::logic_error("access reservation requires its live exclusive owner token");
    const auto ticket=m_speculationPollState.load(std::memory_order_acquire);
    refreshSpeculationChangesLocked();
    if (!ticket || ticket->load(std::memory_order_acquire) || m_speculationChanges)
        throw std::logic_error("access reservation requires an uncancelled poll ticket");
    // Do not renew a reservation ahead of readers/writers released by the
    // preceding rollback. Their protected callback must linearize first.
    if (m_externalLockWaiters.load(std::memory_order_acquire))
        throw std::logic_error("accepted-state access is already waiting");
    m_speculationAccessFailed=false;
    m_speculationAccessReserved=true;
    m_borrowedAccessBlocked->store(AcceptedAccessView::Reserved,std::memory_order_release);
}

AcceptedAccessPermit Scheduler::speculationAccessPermit(uint64_t token) {
    std::lock_guard lock(m_mutex);
    if(!token || token!=m_speculationToken || m_speculationDraining || m_speculationAccessFailed ||
       m_speculationOwner!=std::this_thread::get_id() || !m_speculationAccessReserved)
        throw std::logic_error("private CPU access requires its reserved live owner fence");
    const auto ticket=m_speculationPollState.load(std::memory_order_acquire);
    refreshSpeculationChangesLocked();
    if(!ticket || ticket->load(std::memory_order_acquire) || m_speculationChanges)
        throw std::logic_error("private CPU access requires an uncancelled poll ticket");
    if(!m_speculationAccessPermit)m_speculationAccessPermit=std::make_shared<std::atomic<bool>>(true);
    return AcceptedAccessPermit(acceptedAccessView(),m_speculationAccessPermit);
}

bool Scheduler::admitSpeculationAccessLocked(std::unique_lock<std::mutex>& lock,bool blocking) {
    if (!m_speculationAccessReserved) return true;
    if (m_speculationOwner==std::this_thread::get_id() && m_speculationDraining) return true;
    m_speculationChanges|=SpeculationAccessRequested;
    cancelSpeculationPoll();
    if (!blocking) return false;
    if (m_speculationOwner==std::this_thread::get_id())
        throw std::logic_error("owner accepted-state access during a private probe");
    // Capture this fence, not a later one that might be opened while unlocked.
    // Interrupt callbacks may schedule work and must never run under m_mutex.
    // The external-waiter count prevents renewal ahead of this accessor.
    const auto interrupt=m_speculationInterrupt;
    lock.unlock();
    invokeSpeculationInterrupt(interrupt);
    lock.lock();
    m_speculationAccessWake.wait(lock,[this]{return !m_speculationAccessReserved || m_speculationAccessFailed;});
    if (m_speculationAccessFailed)
        throw std::runtime_error("accepted state unavailable after speculation rollback failure");
    return true;
}

bool Scheduler::commitSpeculationAt(uint64_t token,uint64_t acceptedNs,const std::function<bool()>& commit) {
    std::unique_lock lock(m_mutex);
    if(m_speculationDeferredCommit)
        throw std::logic_error("deferred accepted commit is owned by the Scheduler frontier");
    return finishSpeculationCommitLocked(lock,token,acceptedNs,commit);
}

bool Scheduler::finishSpeculationCommitLocked(std::unique_lock<std::mutex>& lock,uint64_t token,uint64_t acceptedNs,
                                               const std::function<bool()>& commit) {
    if (!token || token!=m_speculationToken || m_speculationDraining ||
        m_speculationOwner!=std::this_thread::get_id() || !m_speculationAccessReserved || !commit)
        throw std::logic_error("accepted commit requires its reserved live owner fence");
    if (acceptedNs!=m_nowNs)
        throw std::invalid_argument("private commit cannot change accepted time");
    const auto ticket=m_speculationPollState.load(std::memory_order_acquire);
    if (!ticket) throw std::logic_error("accepted commit requires its live poll ticket");
    auto valid=[&] {
        refreshSpeculationChangesLocked();
        return !m_speculationChanges && !ticket->load(std::memory_order_acquire) &&
            (!m_speculationInputRequested || m_speculationInputClosed);
    };
    if (!valid()) { cancelSpeculationPoll(); return false; }
    // Never take the borrowed interrupt mutex under m_mutex: an invocation
    // may still be querying/scheduling through this Scheduler. Access remains
    // gated while unlocked, and any ingress in this gap is revalidated.
    const auto interrupt=m_speculationInterrupt;
    m_speculationInterruptArmed.store(false,std::memory_order_release);
    m_speculationDraining=true;
    lock.unlock();
    if (interrupt) {
        std::lock_guard borrowed(interrupt->mutex);
        interrupt->active=false;
    }
    lock.lock();
    m_speculationDraining=false;
    if (!valid()) { cancelSpeculationPoll(); return false; }
    bool accepted=false;
    try { accepted=commit(); }
    catch (...) { cancelSpeculationPoll(); throw; }
    if (!accepted) { cancelSpeculationPoll(); return false; }
    // No fallible participant work follows the commit. Retire the ticket
    // and fence before waking observers, all under the same accepted lock.
    cancelSpeculationPoll();
    m_speculationPollArmed.store(false,std::memory_order_release);
    m_speculationPollState.store({},std::memory_order_release);
    m_inputDomain.retireTicket();
    m_speculationRollback={};
    m_speculationInterrupt={};
    m_speculationToken=0;
    m_speculationOwner={};
    m_speculationDeferredCommit=false;
    m_speculationDeferredNs=0;
    m_speculationDeferredAction={};
    m_speculationAccessReserved=false;
    m_speculationAccessFailed=false;
    if(m_speculationAccessPermit)m_speculationAccessPermit->store(false,std::memory_order_release);
    m_speculationAccessPermit.reset();
    m_borrowedAccessBlocked->store(AcceptedAccessView::Accepted,std::memory_order_release);
    m_speculationAccessWake.notify_all();
    return true;
}

bool Scheduler::deferSpeculationCommitAt(uint64_t token,uint64_t acceptedNs,std::function<bool()> commit) {
    std::lock_guard lock(m_mutex);
    if(!token || token!=m_speculationToken || m_speculationDraining ||
       m_speculationOwner!=std::this_thread::get_id() || !m_speculationAccessReserved || !commit ||
       m_speculationDeferredCommit)
        throw std::logic_error("deferred accepted commit requires its reserved live owner fence");
    if(acceptedNs<=m_nowNs)throw std::invalid_argument("deferred accepted commit must be in the future");
    refreshSpeculationChangesLocked();
    const auto ticket=m_speculationPollState.load(std::memory_order_acquire);
    const bool synchronousMayReturnEarly=!isCurrentThreadWorker() &&
        (m_flowControl || m_consumerAdvanceLimit || m_advanceLimit || m_exactAdvanceLimit);
    if(!ticket || ticket->load(std::memory_order_acquire) || m_speculationChanges ||
       !m_speculationInputRequested || !m_speculationInputClosed || acceptedNs>m_speculationDeadlineNs ||
       acceptedNs>=m_events.nextTimeNs() || !m_runUntilActive || acceptedNs>m_runUntilTargetNs || synchronousMayReturnEarly) {
        cancelSpeculationPoll();return false;
    }
    m_speculationDeferredNs=acceptedNs;
    m_speculationDeferredAction=std::move(commit);
    m_speculationDeferredCommit=true;
    return true;
}

void Scheduler::rollbackSpeculationLocked(std::unique_lock<std::mutex>& lock) {
    if (m_speculationDraining)
        throw std::logic_error("recursive speculation rollback");
    if (!m_speculationToken) return;
    if (m_speculationOwner != std::this_thread::get_id())
        throw std::logic_error("speculation rollback requires its owner");
    auto rollback = std::move(m_speculationRollback);
    auto interrupt = std::move(m_speculationInterrupt);
    m_speculationInterruptArmed.store(false,std::memory_order_release);
    cancelSpeculationPoll();
    m_speculationPollArmed.store(false,std::memory_order_release);
    m_speculationPollState.store({},std::memory_order_release);
    m_inputDomain.retireTicket();
    m_speculationDraining = true;
    lock.unlock();
    try {
        if (interrupt) {
            std::lock_guard borrowed(interrupt->mutex);
            interrupt->active = false;
        }
        rollback();
    } catch (...) {
        lock.lock();
        m_speculationRollback = std::move(rollback);
        if (interrupt && interrupt->invoked.load(std::memory_order_acquire)) m_speculationChanges |= SpeculationInterruptRequested;
        if (interrupt && interrupt->failed.load(std::memory_order_acquire)) m_speculationChanges |= SpeculationInterruptFailed;
        m_speculationDraining = false;
        if (m_speculationAccessReserved) {
            m_speculationAccessFailed=true;
            m_speculationAccessWake.notify_all();
        }
        throw;
    }
    lock.lock();
    m_speculationDraining = false;
    m_speculationToken = 0;
    m_speculationOwner = {};
    m_speculationDeferredCommit=false;
    m_speculationDeferredNs=0;
    m_speculationDeferredAction={};
    m_speculationAccessReserved=false;
    m_speculationAccessFailed=false;
    if(m_speculationAccessPermit)m_speculationAccessPermit->store(false,std::memory_order_release);
    m_speculationAccessPermit.reset();
    m_borrowedAccessBlocked->store(AcceptedAccessView::Accepted,std::memory_order_release);
    m_speculationAccessWake.notify_all();
}

void Scheduler::rollbackSpeculation(uint64_t token) {
    std::unique_lock lock(m_mutex);
    if (!token || token != m_speculationToken)
        throw std::logic_error("stale speculation token");
    rollbackSpeculationLocked(lock);
}

bool Scheduler::processNextEventLocked(std::unique_lock<std::mutex>& lock) {
    if(m_speculationDeferredCommit){
        refreshSpeculationChangesLocked();
        if(m_speculationChanges)rollbackSpeculationLocked(lock);
    }
    EventQueue::Event event = m_events.popNext();
    publishQueueLocked();
    if (m_profilingEnabled.load(std::memory_order_relaxed))
        m_eventsProcessed.fetch_add(1, std::memory_order_relaxed);
    // Um evento agendado por outra thread para um instante que a worker já passou é processado
    // AGORA: o relógio nunca volta (antes m_nowNs recuava para event.timeNs).
    setNowLocked(std::max(event.timeNs, m_nowNs));

    if (event.markComponentDirty && event.componentIndex != kNoComponent) m_dirty.insert(event.componentIndex);
    const EventCallback& callback = event.timer ? event.timer->m_callback : event.callback;
    if(!callback && !m_beforeEvent)return true;
    m_quietEvent = false;
    const size_t dirtyBefore = m_dirty.size();
    const auto previousOwner = m_settledCallbackOwner;
    m_settledCallbackOwner = event.timer && event.timer->m_afterSettled
        ? std::this_thread::get_id() : std::thread::id{};
    lock.unlock();
    try {
        bool prepared=true;
        try {
            if(m_beforeEvent)m_beforeEvent(m_nowNs,event.timer.get());
        } catch (...) {
            if(!m_beforeEventFailure)throw;
            pause();
            m_beforeEventFailure(std::current_exception());
            prepared=false;
        }
        if(prepared && callback)callback();
    } catch (...) {
        lock.lock();
        m_settledCallbackOwner = previousOwner;
        rollbackSpeculationLocked(lock);
        throw;
    }
    lock.lock();
    m_settledCallbackOwner = previousOwner;
    if(!m_speculationDeferredCommit)rollbackSpeculationLocked(lock);
    mergePendingDirtyLocked();
    return !m_quietEvent || m_dirty.size() != dirtyBefore;
}

bool Scheduler::artifactAnsweredSoon(uint64_t observedWork, uint64_t observedAdvance) {
    if (!m_artifact.news || !m_artifact.watch) return false;
    // LASECSIMUL_LOCKSTEP_SPIN_US=0 desliga (o QEMU lê a mesma variável).
    static const std::chrono::microseconds kSpin = [] {
        const char* text = std::getenv("LASECSIMUL_LOCKSTEP_SPIN_US");
        if (text && *text) return std::chrono::microseconds(std::max(0, std::atoi(text)));
        return std::chrono::microseconds(std::thread::hardware_concurrency() > 2 ? 50 : 0);
    }();
    const auto arrived = [&] {
        return m_artifact.news() || m_workGeneration.load(std::memory_order_acquire) != observedWork ||
               m_advanceLimitGeneration.load(std::memory_order_acquire) != observedAdvance ||
               !m_running.load(std::memory_order_acquire) || m_paused.load(std::memory_order_acquire);
    };
    if (arrived()) return true;
    // LQEMU P5: o MCU é uma fibra desta thread -- executá-lo é a espera, sem girar e sem dormir.
    if (m_artifact.drive && m_artifact.drive()) {
        if (arrived()) return true;
        m_artifact.watch(false); // vai dormir: o laço principal do QEMU volta a tocar a campainha
        return arrived();
    }
    if (kSpin.count() > 0 && hostHasSpareCores() && (m_spinTrust > 0 || ++m_spinSkipped % 32 == 0)) {
        const auto deadline = std::chrono::steady_clock::now() + kSpin;
        bool found = false;
        do {
            for (int i = 0; i < 4; ++i) hostCpuRelax();
            found = arrived();
        } while (!found && std::chrono::steady_clock::now() < deadline);
        m_spinTrust = found ? std::min(m_spinTrust + 1, kSpinTrust) : std::max(m_spinTrust - 2, 0);
        if (found) return true;
    }
    m_artifact.watch(false);
    return arrived();
}

uint64_t Scheduler::refreshConsumerAdvanceLimit() {
    if(!m_consumerAdvanceLimit) return UINT64_MAX;
    const auto limit=m_consumerAdvanceLimit();
    const uint64_t value=limit.value_or(UINT64_MAX);
    m_consumerAdvanceSnapshotNs.store(value,std::memory_order_release);
    return value;
}

void Scheduler::reconcileAcceptedInputsLocked(std::unique_lock<std::mutex>& lock) {
    if (!m_acceptedInputs || !m_lastSettleConverged) return;
    const size_t limit = m_maxNonLinearIterations.load(std::memory_order_relaxed);
    size_t rounds = 0;
    while (m_lastSettleConverged) {
        if (m_stopRequested.load(std::memory_order_acquire) ||
            m_paused.load(std::memory_order_acquire)) return;
        m_acceptedInputs(m_nowNs);
        mergePendingDirtyLocked();
        if (m_dirty.empty()) return;
        // Preserve dirty work and withhold publication on a feedback loop.
        if (limit && rounds >= limit) { m_lastSettleConverged = false; return; }
        ++rounds;
        settleUntilStableLocked(lock);
    }
}

void Scheduler::runUntil(uint64_t targetTimeNs) {
    // Recover a failed rollback before any artifact, command or model callback.
    {
        std::unique_lock lock(m_mutex);
        rollbackSpeculationLocked(lock);
    }
    if (m_ownerParked.load(std::memory_order_acquire) && !isCurrentThreadWorker()) {
        submitOwnerTask([this,targetTimeNs]{runUntil(targetTimeNs);}).get();
        return;
    }
    // O callback só roda no caminho síncrono. A worker de start() já o executou antes de publicar
    // m_running=true, garantindo que um novo plano nunca seja publicado durante RUN.
    if (!isRunning()) runBeforeExecution();
    if (m_artifact.service) m_artifact.service();
    std::unique_lock<std::mutex> lock(m_mutex);
    if(m_runUntilActive)throw std::logic_error("recursive Scheduler runUntil");
    m_runUntilActive=true;m_runUntilTargetNs=targetTimeNs;
    struct RunUntilActiveReset { bool& active; ~RunUntilActiveReset(){active=false;} } activeReset{m_runUntilActive};
    const bool initialWork = settleUntilStableLocked(lock);
    if (initialWork) reconcileAcceptedInputsLocked(lock);
    if (initialWork && m_lastSettleConverged && m_stableStep) m_stableStep(m_nowNs);

    const bool tracing = mcu::diag::traceEnabled(); // LASECSIMUL_MCU_CONSUMER_TRACE=1, ver ConsumerTrace.hpp
    const auto interrupted = [&] {
        return m_stopRequested.load(std::memory_order_acquire) || m_paused.load(std::memory_order_acquire) ||
            (isRunning() && isCurrentThreadWorker() && m_ownerTaskPending.load(std::memory_order_acquire));
    };
    const auto tracedSettle = [&](uint64_t& settleNs) {
        if (!tracing) {
            settleUntilStableLocked(lock);
            return;
        }
        const auto t0 = std::chrono::steady_clock::now();
        const uint64_t cpu0 = mcu::diag::currentThreadCpuTimeNs();
        const uint64_t nowBefore = m_nowNs, stepBefore = m_currentTimeStepNs;
        const uint64_t iterationsBefore = m_settleIterations.load(std::memory_order_relaxed);
        settleUntilStableLocked(lock);
        const uint64_t wallNs = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - t0).count());
        settleNs += wallNs;
        mcu::diag::traceSettleCall(mcu::diag::SettleCallEntry{
            /*hostTsNs=*/0, wallNs, mcu::diag::currentThreadCpuTimeNs() - cpu0, nowBefore, m_nowNs, stepBefore,
            m_settleIterations.load(std::memory_order_relaxed) - iterationsBefore});
    };

    const auto due = [&](uint64_t timeNs) { return !m_events.empty() && m_events.nextTimeNs() <= timeNs; };

    // O passo em curso vai de stepStartNs a m_nowNs. Um temporizador que não mudou nada (o ESP32 escreveu um
    // registrador, um byte do SPI chegou ao display) anda o relógio sem fechá-lo: achado 2026-12-12, cada um
    // custava um passo inteiro (assentar duas vezes, commit, instrumentos) e eram dezenas de milhares por
    // segundo simulado.
    uint64_t stepStartNs = m_nowNs;

    // Achado 2026-12-12: um evento que já venceu é processado mesmo sem espaço para avançar. Com o ESP32
    // em lockstep o teto pode parar exatamente em m_nowNs; um despertar agendado para esse instante
    // ficava na fila, o Core publicava ao QEMU um instante 1 ns antes dele e os dois esperavam um pelo
    // outro para sempre. Só os eventos até o alvo: os que o guest ainda não alcançou esperam por ele.
    while (m_nowNs > stepStartNs || stepStartNs < targetTimeNs || due(targetTimeNs)) {
        if(m_speculationDeferredCommit){
            refreshSpeculationChangesLocked();
            const auto ticket=m_speculationPollState.load(std::memory_order_acquire);
            if(m_speculationChanges || !ticket || ticket->load(std::memory_order_acquire))rollbackSpeculationLocked(lock);
        }
        if(m_consumerAdvanceLimit) {
            const uint64_t limit=refreshConsumerAdvanceLimit();
            if(limit<targetTimeNs) targetTimeNs=std::max(limit,m_nowNs);
            if(m_nowNs==stepStartNs && targetTimeNs<=m_nowNs && !due(m_nowNs)) break;
        }
        if(m_flowControl && !m_flowControl()) {
            targetTimeNs=std::min(targetTimeNs,m_nowNs);
            if(m_nowNs==stepStartNs && !due(m_nowNs)) break;
        }
        const bool stopping = interrupted();
        if (stopping && m_nowNs == stepStartNs) break;

        // O alvo pode estar atrás do relógio (teto do lockstep): o passo fica com duração zero.
        const uint64_t openedNs = m_nowNs; // até aqui os eventos já rodaram: o passo não termina antes
        uint64_t nextTime = stopping ? openedNs : std::max(targetTimeNs, openedNs);
        if(m_speculationDeferredCommit)nextTime=std::min(nextTime,m_speculationDeferredNs);
        const uint64_t maxStep = m_maximumTimeStepNs.load(std::memory_order_relaxed);
        const uint64_t selectedStep = m_adaptiveTimeStep && m_currentTimeStepNs > 0
            ? std::min(maxStep, m_currentTimeStepNs) : maxStep;
        bool cappedByStep = false;
        if (selectedStep > 0 && nextTime - stepStartNs > selectedStep) {
            nextTime = std::max(stepStartNs + selectedStep, openedNs);
            cappedByStep = true;
        }
        // Um evento agendado por outra thread para um instante já passado vira um passo de duração
        // zero no instante atual: o relógio nunca volta.
        bool cappedByEvent = false;
        if (m_events.nextTimeNs() < nextTime) {
            nextTime = std::max(m_events.nextTimeNs(), openedNs);
            cappedByEvent = true;
        }
        const uint64_t dueNs = std::min(nextTime, targetTimeNs);

        m_stepDisturbed = false;
        bool eventBoundary = !m_events.empty() && m_events.nextTimeNs() == nextTime;
        if (!stopping && due(dueNs) && m_events.nextIsTimer() && !m_events.nextAfterSettled()) {
            if (!processNextEventLocked(lock) && m_dirty.empty()) continue;
            m_stepDisturbed = eventBoundary = true;
        }
        // Um passo aberto que o erro mandou encolher para antes de um evento já rodado termina nele.
        if (openedNs > stepStartNs && nextTime == openedNs) eventBoundary = true;

        mcu::diag::SchedulerIterEntry iterTrace{};
        const auto iterationStart = tracing ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        const uint64_t iterationCpuStart = tracing ? mcu::diag::currentThreadCpuTimeNs() : 0;
        uint64_t settleDurationAccumNs = 0, settleIterationsBefore = 0;
        if (tracing) {
            iterTrace.nowNsBefore = stepStartNs;
            iterTrace.targetTimeNs = targetTimeNs;
            iterTrace.currentTimeStepNs = m_currentTimeStepNs;
            iterTrace.hasCommitCallback = m_commitTimeStep ? 1 : 0;
            iterTrace.nextTime = nextTime;
            iterTrace.maximumTimeStepNs = maxStep;
            iterTrace.eventBoundary = eventBoundary ? 1 : 0;
            settleIterationsBefore = m_settleIterations.load(std::memory_order_relaxed);
            if (cappedByEvent) {
                mcu::diag::traceNextTimeLimiter(mcu::diag::NextTimeLimiter::Event);
                mcu::diag::traceEventLimiterSample(nextTime - stepStartNs,
                                                   m_events.empty() ? kNoComponent : m_events.nextComponentIndex());
            } else {
                mcu::diag::traceNextTimeLimiter(cappedByStep ? mcu::diag::NextTimeLimiter::Step
                                                             : mcu::diag::NextTimeLimiter::Target);
            }
        }
        const auto finishTrace = [&] {
            if (!tracing) return;
            iterTrace.nowNsAfter = m_nowNs;
            iterTrace.settleDurationNs = settleDurationAccumNs;
            iterTrace.settleIterationsDelta = m_settleIterations.load(std::memory_order_relaxed) - settleIterationsBefore;
            iterTrace.iterationWallNs = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - iterationStart).count());
            iterTrace.iterationCpuNs = mcu::diag::currentThreadCpuTimeNs() - iterationCpuStart;
            iterTrace.settleConverged = m_lastSettleConverged ? 1 : 0;
            mcu::diag::traceSchedulerIter(iterTrace);
        };

        const uint64_t previousTime = stepStartNs;
        setNowLocked(nextTime);
        if (m_beginTimeStep && nextTime > previousTime) m_beginTimeStep(previousTime, nextTime);

        // Move settled timers behind all ordinary work at this instant. This
        // cannot block an input queued behind a sampler that is needed for
        // convergence. A complete rotation preserves sampler FIFO order.
        std::shared_ptr<Timer> firstSettled;
        while (due(dueNs) && !interrupted()) {
            if(m_events.nextAfterSettled()) {
                if(m_events.nextTimer()==firstSettled)break;
                if(!firstSettled)firstSettled=m_events.nextTimer();
                auto event=m_events.popNext();
                m_events.set(event.timer,event.timeNs,event.hard,event.quiet);publishQueueLocked();
                continue;
            }
            firstSettled.reset();
            m_stepDisturbed = processNextEventLocked(lock) || m_stepDisturbed;
        }
        tracedSettle(settleDurationAccumNs);
        bool accepted = true;
        if (m_commitTimeStep && nextTime > previousTime) {
            const TimeStepDecision decision = m_commitTimeStep(previousTime, nextTime, eventBoundary);
            accepted = decision.accept;
            if (tracing) { iterTrace.commitAccepted = accepted ? 1 : 0; iterTrace.errorRatio = decision.errorRatio; }
            const uint64_t attempted = nextTime - previousTime;
            if (!decision.accept && !eventBoundary && attempted > m_minimumTimeStepNs) {
                setNowLocked(openedNs);
                const double factor = std::clamp(0.9 / std::sqrt(std::max(decision.errorRatio, 1e-12)), 0.2, 0.8);
                m_currentTimeStepNs = std::max<uint64_t>(m_minimumTimeStepNs,
                    static_cast<uint64_t>(static_cast<double>(attempted) * factor));
                finishTrace();
                continue;
            }
            if (m_adaptiveTimeStep) {
                const double factor = decision.errorRatio > 1e-12
                    ? std::clamp(0.9 / std::sqrt(decision.errorRatio), 0.5, 2.0) : 2.0;
                const uint64_t grown = std::clamp<uint64_t>(
                    static_cast<uint64_t>(static_cast<double>(attempted) * factor), m_minimumTimeStepNs, maxStep);
                // Achado 2026-12-12: um passo cortado por um evento recomeçava do tamanho do corte e dobrava até
                // voltar ao normal. Com o ESP32 escrevendo num display eram ~180 mil passos por segundo
                // simulado que não serviam a nada. Só recomeça pequeno quando há o que integrar e algo mudou.
                const bool cutWithoutReason = eventBoundary ? !m_stepDisturbed : attempted < selectedStep && factor >= 2.0;
                m_currentTimeStepNs = !decision.integrating ? maxStep
                                      : cutWithoutReason    ? std::max(grown, m_currentTimeStepNs)
                                                            : grown;
            }
        }
        // O commit de um participante lockstep pode publicar novas saídas no MESMO timestamp
        // aceito (FPGA/GHDL). Assente esse trabalho antes de publicar o stable step/telemetria;
        // quando o commit não marcou nada dirty, o caminho custa apenas a checagem da fila vazia.
        if (accepted) tracedSettle(settleDurationAccumNs);
        if (accepted) reconcileAcceptedInputsLocked(lock);
        if (accepted && m_lastSettleConverged && m_stableStep) m_stableStep(m_nowNs);
        if(m_speculationDeferredCommit){
            refreshSpeculationChangesLocked();
            const auto ticket=m_speculationPollState.load(std::memory_order_acquire);
            if(!accepted || !m_lastSettleConverged || interrupted() || m_speculationChanges || !ticket ||
               ticket->load(std::memory_order_acquire) || m_nowNs>m_speculationDeferredNs){
                rollbackSpeculationLocked(lock);
            }else if(m_nowNs==m_speculationDeferredNs){
                const auto token=m_speculationToken;
                const auto commit=m_speculationDeferredAction;
                try{
                    if(!finishSpeculationCommitLocked(lock,token,m_nowNs,commit))rollbackSpeculationLocked(lock);
                }catch(...){
                    rollbackSpeculationLocked(lock);
                    throw;
                }
            }
        }
        // A CPU/sample timer may inspect only the accepted, published state.
        // Do not remove it on rejection/nonconvergence/pause. One callback
        // per pass lets any same-time work it adds settle before the next.
        if (accepted && m_lastSettleConverged && !interrupted() && due(dueNs) && m_events.nextAfterSettled())
            processNextEventLocked(lock);
        if (accepted && m_profilingEnabled.load(std::memory_order_relaxed))
            m_timeSteps.fetch_add(1, std::memory_order_relaxed);
        stepStartNs = m_nowNs;
        finishTrace();
    }
    if(m_speculationDeferredCommit)rollbackSpeculationLocked(lock);
}

void Scheduler::runBeforeExecution() {
    if (!m_beforeExecution) {
        m_beforeExecutionPending.store(false,std::memory_order_release);
        return;
    }
    m_beforeExecution();
    m_beforeExecutionPending.store(false,std::memory_order_release);
}

void Scheduler::step(uint64_t deltaNs) {
    uint64_t targetTimeNs = 0;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        targetTimeNs = m_nowNs + deltaNs;
    }
    runUntil(targetTimeNs);
}

void Scheduler::reset() {
    stop();

    std::lock_guard<std::mutex> lock(m_mutex);
    resetStateLocked();
}
void Scheduler::resetStateLocked() {
    m_inputDomain.reset();
    m_dirty.clear();
    {
        std::lock_guard<std::mutex> pendingLock(m_pendingDirtyMutex);
        m_pendingDirty.clear();
        m_hasPendingDirty.store(false, std::memory_order_release);
    }
    m_events.clear();
    publishQueueLocked();
    m_resetGeneration.fetch_add(1, std::memory_order_release);
    setNowLocked(0);
    m_paused.store(false);
}
void Scheduler::parkOwnerAndReset() {
    if(!isCurrentThreadWorker())throw std::runtime_error("parkOwnerAndReset requires an owner task");
    {
        std::unique_lock lock(m_mutex);
        rollbackSpeculationLocked(lock);
        m_ownerParked.store(true,std::memory_order_release);
        resetStateLocked();
    }
    m_flowControlWaiting.store(false,std::memory_order_release);
    signalWorkAvailable();m_pacingWake.notify_all();
}

std::future<void> Scheduler::submitOwnerTask(std::function<void()> action) {
    auto task=std::make_shared<std::packaged_task<void()>>(std::move(action));
    auto future=task->get_future();
    {
        std::lock_guard lock(m_ownerTaskMutex);
        if(!m_running.load(std::memory_order_acquire))throw std::runtime_error("Scheduler owner worker is not running");
        m_ownerTasks.emplace_back([task]{(*task)();});m_ownerTaskPending.store(true,std::memory_order_release);
    }
    signalWorkAvailable();return future;
}
void Scheduler::start() {
    {
        std::unique_lock lock(m_mutex);
        rollbackSpeculationLocked(lock);
    }
    if (m_failNextStartForTesting.exchange(false, std::memory_order_acq_rel))
        throw std::runtime_error("Scheduler::start failure injected for test");
    if(hasOwnerWorker() && m_ownerParked.load(std::memory_order_acquire)) {
        auto restart=[this]{
            if(!m_ownerParked.load(std::memory_order_acquire))return;
            runBeforeExecution();
            m_stopRequested.store(false,std::memory_order_release);
            m_ownerParked.store(false,std::memory_order_release);
        };
        if(isCurrentThreadWorker())restart();else submitOwnerTask(std::move(restart)).get();
        signalWorkAvailable();return;
    }
    if (!m_running.load(std::memory_order_acquire)) runBeforeExecution();
    if (m_running.exchange(true)) return;
    m_stopRequested.store(false);

    m_thread = std::thread([this] {
        m_workerThreadId.store(std::this_thread::get_id(), std::memory_order_release);

        // Mede a granularidade efetiva de espera do host. No Windows ela pode ser muito maior que
        // a resolução anunciada por steady_clock; dormir a cada passo de 100 us faria cada passo
        // custar ~15,6 ms. O pacing acumula avanço até esta granularidade, sem alterar o passo.
        std::chrono::steady_clock::duration pacingQuantum{1};
        bool pacingCalibrated = false;
        auto pacingWallOrigin = std::chrono::steady_clock::now();
        uint64_t pacingSimOriginNs = nowNs();
        double pacingRate = m_realTimeRate.load(std::memory_order_relaxed);
        const auto publishPacingAnchor = [&] {
            std::lock_guard<std::mutex> anchorLock(m_pacingAnchorMutex);
            m_pacingAnchor = {pacingWallOrigin, pacingSimOriginNs, pacingCalibrated ? pacingRate : 0.0};
        };
        publishPacingAnchor();
        uint64_t pacingResetGeneration=m_resetGeneration.load(std::memory_order_acquire);

        while (m_running.load()) {
            std::deque<std::function<void()>> ownerTasks;
            {std::lock_guard lock(m_ownerTaskMutex);ownerTasks.swap(m_ownerTasks);m_ownerTaskPending.store(false,std::memory_order_release);}
            for(auto& task:ownerTasks)if(m_running.load(std::memory_order_acquire) && !m_stopRequested.load(std::memory_order_acquire))task();
            if(!m_running.load(std::memory_order_acquire))break;
            const auto resetGeneration=m_resetGeneration.load(std::memory_order_acquire);
            if(resetGeneration!=pacingResetGeneration){
                pacingResetGeneration=resetGeneration;pacingWallOrigin=std::chrono::steady_clock::now();pacingSimOriginNs=nowNs();publishPacingAnchor();
            }
            if(m_ownerParked.load(std::memory_order_acquire)){
                const auto observed=m_workGeneration.load(std::memory_order_acquire);bool shouldWait;
                {
                    std::lock_guard lock(m_mutex);
                    // Editing a stopped graph is still serialized on its
                    // resident owner. No solver/rest/artifact callback runs.
                    if(m_commandDrain)m_commandDrain();
                    shouldWait=m_running.load(std::memory_order_acquire) && m_ownerParked.load(std::memory_order_acquire) &&
                        !m_ownerTaskPending.load(std::memory_order_acquire) && !(m_commandPending && m_commandPending());
                }
                if(shouldWait)m_workGeneration.wait(observed,std::memory_order_acquire);
                pacingWallOrigin=std::chrono::steady_clock::now();pacingSimOriginNs=nowNs();publishPacingAnchor();
                continue;
            }
            if (m_paused.load()) {
                // Leia a geração ANTES de inspecionar o estado. Se trabalho chegar depois desta
                // leitura, atomic::wait(observed) não bloqueia; se já tinha chegado antes, a
                // inspeção protegida abaixo o encontra. Assim não existe a janela "predicado falso
                // -> notify cedo demais -> espera eterna" de condition_variable.
                const uint64_t observedWork = m_workGeneration.load(std::memory_order_acquire);
                bool shouldWait = false;
                {
                    std::unique_lock<std::mutex> lock(m_mutex);
                    // Pausado != parado: a fila de comandos ainda precisa ser drenada aqui, senão
                    // editar uma propriedade com a simulação pausada travaria pra sempre.
                    if (m_rest) m_rest();
                    if (m_commandDrain) m_commandDrain();
                    if (m_artifact.watch) {
                        m_artifact.watch(true); // cada volta responde a uma campainha: a próxima volta a tocar
                        m_artifact.watch(false);
                    }
                    shouldWait = m_running.load(std::memory_order_acquire) &&
                                 m_paused.load(std::memory_order_acquire) &&
                                 !m_ownerTaskPending.load(std::memory_order_acquire) &&
                                 !(m_commandPending && m_commandPending());
                }
                if (shouldWait) m_workGeneration.wait(observedWork, std::memory_order_acquire);
                // Paused wall time is deliberately outside the simulation clock.
                pacingWallOrigin = std::chrono::steady_clock::now();
                pacingSimOriginNs = nowNs();
                publishPacingAnchor();
                continue;
            }

            // A slow lossless consumer holds time, not the command queue or user pause.
            const auto flowWork=m_workGeneration.load(std::memory_order_acquire);
            const auto flowAdvance=m_advanceLimitGeneration.load(std::memory_order_acquire);
            const uint64_t consumerLimit=refreshConsumerAdvanceLimit();
            const bool consumerBlocked=consumerLimit!=UINT64_MAX && consumerLimit<=nowNs();
            const bool flowBlocked=consumerBlocked || (m_flowControl && !m_flowControl());
            m_flowControlWaiting.store(flowBlocked,std::memory_order_release);
            if(flowBlocked) {
                runUntil(nowNs()); // finish same-instant work; never drive a future artifact slice.
                if(consumerBlocked && m_timeSettled) {
                    refreshConsumerAdvanceLimit();
                    m_timeSettled(nowNs(),m_nextEventSnapshotNs.load(std::memory_order_acquire),
                                  m_nextHardEventSnapshotNs.load(std::memory_order_acquire));
                }
                m_workerTimedWait.store(true,std::memory_order_seq_cst);
                std::unique_lock<std::mutex> lock(m_pacingMutex);
                m_pacingWake.wait_for(lock,std::chrono::milliseconds(5),[&] {
                    return !m_running.load(std::memory_order_acquire) || m_paused.load(std::memory_order_acquire) ||
                        m_ownerTaskPending.load(std::memory_order_acquire) ||
                        m_workGeneration.load(std::memory_order_acquire)!=flowWork ||
                        m_advanceLimitGeneration.load(std::memory_order_acquire)!=flowAdvance;
                });
                m_workerTimedWait.store(false,std::memory_order_relaxed);
                lock.unlock();
                // Consumer backpressure is outside simulated time, just like user pause.
                // Releasing a hold must not trigger a burst to catch up with that wall time.
                pacingWallOrigin=std::chrono::steady_clock::now();
                pacingSimOriginNs=nowNs();
                publishPacingAnchor();
                continue;
            }

            // Cede m_mutex a quem espera em synchronized() antes de retomá-lo (ver synchronized()).
            // Limite de 20 ms: nunca prende a worker se a outra thread demorar a ser escalonada.
            if (m_externalLockWaiters.load(std::memory_order_acquire) > 0) {
                const auto yieldDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(20);
                while (m_externalLockWaiters.load(std::memory_order_acquire) > 0 &&
                       std::chrono::steady_clock::now() < yieldDeadline) {
                    std::this_thread::yield();
                }
            }
            const auto cycleStart = std::chrono::steady_clock::now();
            const uint64_t cycleSimStartNs = nowNs();
            // Antes de escolher até onde ir: um evento que o QEMU já publicou entra na fila do Scheduler.
            if (m_artifact.watch) m_artifact.watch(true);
            if (m_artifact.service) m_artifact.service();
            // Capturadas ANTES de ler o teto (m_advanceLimit) e de rodar runUntil(). Achado
            // 2026-09-29: capturadas depois, um teto que subiu (ou um evento agendado) DURANTE
            // runUntil() já entrava no valor "observado"; a espera abaixo não via mudança e dormia
            // os 5 ms inteiros com o teto já liberado. Uma leitura de GPIO do ESP32 (o QEMU fica
            // parado esperando a resposta) levava 5 ms em ~0,5% das vezes por causa disso.
            const uint64_t cycleAdvanceGen = m_advanceLimitGeneration.load(std::memory_order_acquire);
            const uint64_t cycleWorkGen = m_workGeneration.load(std::memory_order_acquire);
            uint64_t targetTimeNs = 0;
            {
                const uint64_t observedWork = m_workGeneration.load(std::memory_order_acquire);
                std::unique_lock<std::mutex> lock(m_mutex);
                mergePendingDirtyLocked();
                const uint64_t configuredStepNs = m_maximumTimeStepNs.load(std::memory_order_relaxed);
                if (configuredStepNs == 0) {
                    // Lockstep: o artefato pode estar parado esperando o Core chegar ao instante que
                    // publicou, mesmo sem nenhum evento na fila -- avance até lá.
                    const std::optional<uint64_t> exactLimit =
                        m_exactAdvanceLimit ? m_exactAdvanceLimit() : std::nullopt;
                    const bool exactWork = exactLimit && *exactLimit > m_nowNs;
                    if (m_events.empty() && m_dirty.empty() && !exactWork) {
                        // Drena ANTES de decidir se espera -- o `continue` logo abaixo volta pro topo
                        // do laço externo, não cai em runUntil(), então sem isto um comando pendente
                        // (predicado abaixo verdadeiro) faria o wait() retornar na hora (sem bloquear,
                        // predicado já satisfeito) e o `continue` repetir pra sempre -- busy loop, não
                        // um wake legítimo. Drenar aqui aplica o comando (ou, no caso de
                        // sendComponentEvent, marca dirty pra ser pego pelo settle de verdade).
                        if (m_commandDrain) m_commandDrain();
                        mergePendingDirtyLocked();
                        if (m_events.empty() && m_dirty.empty()) {
                            if (m_rest) m_rest();
                            const bool shouldWait =
                                m_running.load(std::memory_order_acquire) &&
                                !m_ownerTaskPending.load(std::memory_order_acquire) &&
                                !m_paused.load(std::memory_order_acquire) &&
                                !(m_commandPending && m_commandPending());
                            const uint64_t idleNowNs = m_nowNs;
                            lock.unlock();
                            refreshConsumerAdvanceLimit();
                            if (m_timeSettled)
                                m_timeSettled(idleNowNs, m_nextEventSnapshotNs.load(std::memory_order_acquire),
                                              m_nextHardEventSnapshotNs.load(std::memory_order_acquire));
                            if (shouldWait && exactLimit && !artifactAnsweredSoon(observedWork, cycleAdvanceGen)) {
                                // Lockstep: o teto exato também sobe sem trabalho novo nenhum (o
                                // artefato publicou um instante adiante) -- acorda com ele. A geração
                                // é a do início do ciclo, lida antes do teto: nada se perde no meio.
                                m_workerTimedWait.store(true, std::memory_order_seq_cst);
                                const auto idleStart = std::chrono::steady_clock::now();
                                std::unique_lock<std::mutex> pacingLock(m_pacingMutex);
                                m_pacingWake.wait(pacingLock, [&] {
                                    return !m_running.load(std::memory_order_acquire) ||
                                           m_paused.load(std::memory_order_acquire) ||
                                           m_workGeneration.load(std::memory_order_acquire) != observedWork ||
                                           m_advanceLimitGeneration.load(std::memory_order_acquire) != cycleAdvanceGen;
                                });
                                pacingLock.unlock();
                                m_workerTimedWait.store(false, std::memory_order_relaxed);
                                m_lockstepIdleWaitNanoseconds.fetch_add(
                                    static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                        std::chrono::steady_clock::now() - idleStart).count()),
                                    std::memory_order_relaxed);
                            } else if (shouldWait && !exactLimit) {
                                m_workGeneration.wait(observedWork, std::memory_order_acquire);
                            }
                        }
                        continue;
                    }
                    targetTimeNs = !m_events.empty() ? m_events.nextTimeNs()
                                   : exactWork        ? *exactLimit
                                                      : m_nowNs;
                } else {
                    targetTimeNs = configuredStepNs > std::numeric_limits<uint64_t>::max() - m_nowNs
                        ? std::numeric_limits<uint64_t>::max() : m_nowNs + configuredStepNs;
                }
            }

            // AdvanceLimitFn: teto ABSOLUTO sobre até onde m_nowNs pode avançar nesta iteração --
            // ver doc-comment do tipo em Scheduler.hpp. Aplicado incondicionalmente (mesmo com
            // realTimeRate()==0/ilimitado -- é uma garantia de corretude, não um modo de pacing).
            // A folga acima da posição de referência é derivada da granularidade de pacing JÁ
            // MEDIDA pra este host (pacingQuantum, calibrado logo abaixo), não uma constante
            // adivinhada -- hosts com boa temporização ficam perto do piso, hosts mais ruidosos
            // recebem mais margem. `advanceLimited` só fica true quando o teto de VERDADE reduziu o
            // alvo (não quando o alvo já ia ser <= cycleSimStartNs por conta própria, ex.: o ramo
            // configuredStepNs==0 com dirty pendente mas sem evento futuro -- ali targetTimeNs==
            // m_nowNs de propósito, runUntil() ainda precisa rodar pra assentar o dirty set NO MESMO
            // instante, não é um caso de "sem espaço pra avançar" do teto).
            bool advanceLimited = false;
            if (m_advanceLimit) {
                if (const std::optional<uint64_t> referencePosition = m_advanceLimit()) {
                    const uint64_t quantumNs = m_pacingQuantumNs.load(std::memory_order_relaxed);
                    const uint64_t leadNs = std::clamp<uint64_t>(2 * quantumNs, kMinAdvanceLeadNs, kMaxAdvanceLeadNs);
                    const uint64_t cap = *referencePosition > std::numeric_limits<uint64_t>::max() - leadNs
                        ? std::numeric_limits<uint64_t>::max() : *referencePosition + leadNs;
                    if (cap < targetTimeNs) {
                        targetTimeNs = cap;
                        advanceLimited = true;
                    }
                }
            }
            bool lockstepCycle = false;
            if (m_exactAdvanceLimit) {
                const std::optional<uint64_t> exactLimit = m_exactAdvanceLimit();
                lockstepCycle = exactLimit.has_value();
                if (exactLimit && *exactLimit < targetTimeNs) {
                    targetTimeNs = *exactLimit;
                    advanceLimited = true;
                }
            }

            // Usa exatamente o mesmo caminho do modo síncrono: callbacks transientes, passo
            // adaptativo, eventos com timestamp, settle e aquisição de instrumentos. Sempre chamado
            // -- nunca pulado -- preserva o comportamento pré-existente do ramo configuredStepNs==0
            // (drena dirty/eventos pendentes mesmo sem avançar o tempo).
            runUntil(targetTimeNs);
            refreshConsumerAdvanceLimit();
            if (m_timeSettled)
                m_timeSettled(nowNs(), m_nextEventSnapshotNs.load(std::memory_order_acquire),
                              m_nextHardEventSnapshotNs.load(std::memory_order_acquire));

            if (advanceLimited && nowNs() == cycleSimStartNs) {
                // O teto de verdade impediu qualquer avanço neste ciclo (não uma falta de trabalho
                // comum) -- espera um pouco em vez de girar sem dormir (a matemática de pacing
                // abaixo, gated em cycleSimEndNs>cycleSimStartNs, não dispara nesse caso).
                if (m_commandDrain) m_commandDrain();
                // Ver doc-comment de notifyAdvanceLimitChanged(): sem checar estes contadores no
                // predicado, um notify_all() daquela função não tinha como acordar esta espera de
                // verdade, e todo ciclo pagava o timeout de 5ms inteiro. Os valores observados são
                // os do início do ciclo (ver cycleAdvanceGen).
                const uint64_t observedAdvanceGen = cycleAdvanceGen;
                const uint64_t observedWorkGen = cycleWorkGen;
                if (lockstepCycle && artifactAnsweredSoon(observedWorkGen, observedAdvanceGen)) continue;
                m_workerTimedWait.store(true, std::memory_order_seq_cst);
                std::unique_lock<std::mutex> pacingLock(m_pacingMutex);
                const auto waitStart = std::chrono::steady_clock::now();
                m_pacingWake.wait_for(pacingLock,
                                      std::chrono::nanoseconds(m_advanceLimitWaitTimeoutNs.load(std::memory_order_relaxed)),
                                      [this, observedAdvanceGen, observedWorkGen] {
                    return !m_running.load(std::memory_order_acquire) || m_paused.load(std::memory_order_acquire) ||
                           m_advanceLimitGeneration.load(std::memory_order_acquire) != observedAdvanceGen ||
                           m_workGeneration.load(std::memory_order_acquire) != observedWorkGen;
                });
                pacingLock.unlock();
                m_workerTimedWait.store(false, std::memory_order_relaxed);
                m_advanceLimitWaitCount.fetch_add(1, std::memory_order_relaxed);
                m_advanceLimitWaitNanoseconds.fetch_add(
                    static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                        std::chrono::steady_clock::now() - waitStart).count()),
                    std::memory_order_relaxed);
                continue;
            }

            const double realTimeRate = m_realTimeRate.load(std::memory_order_relaxed);
            const uint64_t cycleSimEndNs = nowNs();
            if (realTimeRate != pacingRate) {
                pacingRate = realTimeRate;
                pacingWallOrigin = std::chrono::steady_clock::now();
                pacingSimOriginNs = cycleSimEndNs;
                publishPacingAnchor();
            }
            if (realTimeRate > 0.0 && cycleSimEndNs > cycleSimStartNs) {
                if (!pacingCalibrated) {
                    // Uma solicitação não nula revela a resolução real do scheduler do SO; em
                    // particular, 1 ns pode retornar imediatamente e não medir o tick do Windows.
                    const auto probeStart = std::chrono::steady_clock::now();
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    pacingQuantum = std::max(
                        std::chrono::steady_clock::now() - probeStart,
                        std::chrono::steady_clock::duration{1});
                    m_pacingQuantumNs.store(
                        static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(pacingQuantum).count()),
                        std::memory_order_relaxed);
                    pacingCalibrated = true;
                    pacingWallOrigin = std::chrono::steady_clock::now();
                    pacingSimOriginNs = cycleSimEndNs;
                    publishPacingAnchor();
                    continue;
                }
                const auto now = std::chrono::steady_clock::now();
                const long double requiredWallNs = static_cast<long double>(cycleSimEndNs - pacingSimOriginNs) / realTimeRate;
                const auto requiredElapsed = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                    std::chrono::duration<long double, std::nano>(requiredWallNs));
                auto actualElapsed = now - pacingWallOrigin;
                if (lockstepCycle) {
                    // Lockstep: o relógio do guest fica parado esperando o Core, nada dele corre à
                    // frente com o host (o motivo da âncora absoluta abaixo). Um atraso além do
                    // recuperável é perdoado inteiro: a âncora volta ao instante atual e a simulação
                    // segue no ritmo real a partir daqui.
                    //
                    // Achado 2026-12-09 (8-12 estações num servidor thin-client): deslizar a âncora só
                    // o excedente prendia o atraso em exatamente kLockstepMaxPacingLagNs a cada ciclo,
                    // e o cronograma publicado ao QEMU (realTimeScheduleNs) passava a andar no ritmo
                    // do próprio Core, não no do relógio. O controlador de tempo real do QEMU (patch
                    // 0020: só estica enquanto o guest perde ritmo, dv < ds) via ds == dv, voltava o
                    // esticamento a 1x e a estação ficava presa a ~0,27x do tempo real para sempre --
                    // bastava ela atrasar 1 s no boot simultâneo das estações. Zerado, o cronograma
                    // volta a andar no relógio de parede e o QEMU enxerga a perda de ritmo de novo.
                    const auto maxLag = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                        std::chrono::duration<long double, std::nano>(
                            static_cast<long double>(kLockstepMaxPacingLagNs) / realTimeRate));
                    if (actualElapsed > requiredElapsed + maxLag) {
                        pacingWallOrigin = now - requiredElapsed;
                        actualElapsed = requiredElapsed;
                        publishPacingAnchor();
                    }
                }

                // Keep the absolute wall anchor when late. Re-anchoring here
                // discarded every oversleep/boot delay: future MMIO events drifted
                // ever farther ahead and returning ring credit became progressively
                // slower. Catch-up still processes every event and respects advanceLimit.
                if (requiredElapsed > actualElapsed && requiredElapsed - actualElapsed >= pacingQuantum) {
                    const auto deadline = pacingWallOrigin + requiredElapsed;
                    // The guard above already accumulates a host-sized quantum.
                    // Sleep that whole quantum. yield() is NOT a timed wait: spinning
                    // through the final quantum consumed a full CPU and competed with
                    // the artifact whose progress this worker is meant to follow.
                    // Lockstep: o QEMU toca a campainha enquanto a worker dorme aqui (watch(false)), e ela acorda -- um
                    // pedido que não depende do relógio (um passo de I2C de LASEC_AT_I2C_EARLY) é respondido já, não no
                    // fim do sono: a placa ficava parada até 1 ms por resposta. Depois volta a dormir até o mesmo prazo:
                    // um ciclo novo a cada resposta avançava o relógio à frente do tempo real.
                    const bool watchArtifact = lockstepCycle && m_artifact.watch && m_artifact.news && m_artifact.urgent &&
                                               m_artifact.urgent();
                    const auto lateWork = [&] {
                        // Achado 2026-09-29: um evento agendado por outra thread (a thread de poll
                        // do MCU agenda a leitura de GPIO no instante publicado pelo QEMU) para um
                        // instante que este ciclo já passou ficava na fila até o prazo do pacing
                        // (dezenas de ms). Evento futuro continua esperando o pacing normal.
                        return m_ownerTaskPending.load(std::memory_order_acquire) ||
                               (m_workGeneration.load(std::memory_order_acquire) != cycleWorkGen &&
                                m_nextEventSnapshotNs.load(std::memory_order_acquire) <= cycleSimEndNs);
                    };
                    m_workerTimedWait.store(true, std::memory_order_seq_cst);
                    const auto sleepStart = std::chrono::steady_clock::now();
                    for (bool asleep = true; asleep;) {
                        const uint64_t observedNews = m_artifactNewsGeneration.load(std::memory_order_seq_cst);
                        if (watchArtifact) {
                            m_artifact.watch(false);
                            while (m_artifact.news() && std::chrono::steady_clock::now() < deadline) m_artifact.service();
                        }
                        std::unique_lock<std::mutex> pacingLock(m_pacingMutex);
                        bool news = false;
                        const bool woken = m_pacingWake.wait_until(pacingLock, deadline, [&] {
                            if (!m_running.load(std::memory_order_acquire) ||
                                m_paused.load(std::memory_order_acquire) ||
                                m_realTimeRate.load(std::memory_order_relaxed) != pacingRate || lateWork()) {
                                news = false;
                                return true;
                            }
                            news = watchArtifact &&
                                   m_artifactNewsGeneration.load(std::memory_order_acquire) != observedNews;
                            return news;
                        });
                        asleep = woken && news;
                    }
                    m_workerTimedWait.store(false, std::memory_order_relaxed);
                    m_pacingSleepNanoseconds.fetch_add(
                        static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                            std::chrono::steady_clock::now() - sleepStart).count()),
                        std::memory_order_relaxed);
                }
            } else if (realTimeRate <= 0.0) {
                pacingWallOrigin = std::chrono::steady_clock::now();
                pacingSimOriginNs = cycleSimEndNs;
            }
            const auto legacyDelay = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                std::chrono::microseconds(m_targetStepUs.load(std::memory_order_relaxed)));
            if (legacyDelay > std::chrono::steady_clock::duration::zero()) {
                std::unique_lock<std::mutex> pacingLock(m_pacingMutex);
                m_pacingWake.wait_until(pacingLock, cycleStart + legacyDelay, [this] {
                    return !m_running.load(std::memory_order_acquire) ||
                           m_paused.load(std::memory_order_acquire);
                });
            }
        }
        if (m_artifact.watch) m_artifact.watch(false);
        if (m_rest) {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_rest();
        }
        {
            std::unique_lock lock(m_mutex);
            rollbackSpeculationLocked(lock);
        }
    });
}

void Scheduler::stop() {
    {
        std::unique_lock lock(m_mutex);
        if (m_speculationDraining || (m_speculationToken &&
            (m_speculationOwner == std::this_thread::get_id() || !m_thread.joinable())))
            rollbackSpeculationLocked(lock);
    }
    m_stopRequested.store(true);
    // O contador atômico de trabalho torna o wake linearizável mesmo se ele ocorrer antes de a
    // worker entrar no bloqueio de baixo nível. Mantemos a troca sob m_mutex para preservar também
    // a ordenação já estabelecida com o restante do estado do Scheduler.
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_running.store(false);
        m_ownerParked.store(false,std::memory_order_release);
    }
    signalWorkAvailable();
    m_pacingWake.notify_all();
    if (m_thread.joinable() && m_thread.get_id() != std::this_thread::get_id()) {
        m_thread.join();
    }
    {std::lock_guard lock(m_ownerTaskMutex);m_ownerTasks.clear();m_ownerTaskPending.store(false,std::memory_order_release);}
    m_flowControlWaiting.store(false,std::memory_order_release);
    // Drena qualquer comando enfileirado bem no instante em que `m_running` virou false acima --
    // como esse flip acontece ANTES do wake/join, é teoricamente possível a worker checar o topo do
    // laço externo e sair sem mais nenhuma chance de drenar (ver doc-comment de CommandDrainFn). Só
    // seguro AQUI, depois do join(): a worker já terminou de vez, então não há mais ninguém
    // concorrendo com `SimulationSession` nesse instante. Sem isto, `enqueueCommand`/
    // `runViaCommandQueue` de quem enfileirou aquele comando ficaria bloqueado pra sempre.
    if (m_commandDrain) m_commandDrain();
    // A worker thread já terminou (join acima) -- rearma pra não quebrar chamadores SÍNCRONOS de
    // step()/runUntil() feitos depois deste stop() e antes do próximo start() (ex.: `setPauseCondition`
    // resolvendo topologia via `step(0)` enquanto a simulação está parada, ver comentário em Scheduler.hpp).
    m_stopRequested.store(false);
}

std::optional<uint64_t> Scheduler::realTimeScheduleNs() const {
    if (!isRunning() || m_paused.load(std::memory_order_acquire)) return std::nullopt;
    PacingAnchor anchor;
    {
        std::lock_guard<std::mutex> anchorLock(m_pacingAnchorMutex);
        anchor = m_pacingAnchor;
    }
    if (anchor.rate <= 0.0) return std::nullopt;
    const auto elapsed = std::chrono::steady_clock::now() - anchor.wall;
    const long double elapsedNs = elapsed.count() <= 0 ? 0.0L
        : static_cast<long double>(std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count());
    const long double scheduleNs = static_cast<long double>(anchor.simNs) + elapsedNs * anchor.rate;
    // A worker só refaz a âncora no próximo ciclo que avança (zerando o atraso); até lá o atraso
    // visível fica no limite (kLockstepMaxPacingLagNs).
    const uint64_t now = nowNs();
    const uint64_t ceilingNs = now > std::numeric_limits<uint64_t>::max() - kLockstepMaxPacingLagNs
        ? std::numeric_limits<uint64_t>::max() : now + kLockstepMaxPacingLagNs;
    if (scheduleNs >= static_cast<long double>(ceilingNs)) return ceilingNs;
    return static_cast<uint64_t>(scheduleNs);
}

} // namespace lasecsimul::simulation
