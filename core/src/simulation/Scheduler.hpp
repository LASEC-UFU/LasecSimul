#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cmath>
#include <cstdint>
#include <functional>
#include <future>
#include <deque>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>
#include "EventQueue.hpp"
#include "SparseSet.hpp"
#include "InputDomain.hpp"
#include "AcceptedAccess.hpp"

namespace lasecsimul::simulation {

/** Quão de perto um guest com relógio contado por instrução (ESP32 no QEMU, lockstep VNEXT_B) precisa
 * acompanhar um evento da fila. Só o lockstep do MCU lê isto (ver McuComponent::publishLockstepTime);
 * para o resto do Core os dois tipos são eventos iguais, executados no mesmo instante e na mesma ordem.
 *
 * Regra geral (2026-12-09): todo evento é Soft, a menos que quem o agenda diga o contrário. Achado
 * que motivou a regra: cada evento periódico do circuito (amostra de gerador, borda de clock, passo
 * de bloco de controle, scan de PLC/Python/Modbus, amostra de portadora HART) parava o QEMU numa ida e
 * volta com o Core; cinco geradores deixavam a simulação a 0,2x do tempo real. Um componente do
 * circuito não precisa saber disso: ele diz QUANDO algo acontece, o MCU decide quão de perto segue.
 *
 * Por que Soft é seguro para qualquer componente do circuito: o guest só vê o que o circuito fez
 *  - lendo um periférico de entrada (GPIO_IN, ADC, PCNT, MCPWM, RMT, TWAI) -- toda leitura a partir
 *    do próximo evento de QUALQUER tipo (o horizonte de entrada) sincroniza antes e vê o valor exato;
 *  - por uma interrupção -- armar uma (GPIO_PINn_REG) sincroniza o QEMU na hora, e com uma armada o
 *    MCU trata todo evento como Hard (vnextBGpioInterruptArmedLocked).
 * Hard sobra para o que entra no guest sem leitura nem interrupção de pino: os despertares do
 * próprio MCU (poll, byte no FIFO de RX da UART, fim de quadro RMT/TWAI). Um componente novo, periódico
 * ou não, herda Soft sem fazer nada; só quem empurra dado para dentro do guest pede Hard. */
enum class LockstepSync : uint8_t {
    Soft,
    Hard,
    /** Suave, e sem caminho a entrada de MCU nenhuma (mcu_abi.h 3.12: o despertar de um modulo cujas saidas nao voltam ao
     * firmware pelo circuito). Nem uma interrupcao armada o ve: so' o horizonte de leitura conta com ele. */
    Quiet,
};

class Scheduler {
public:
    struct MetricsSnapshot {
        bool enabled = false;
        uint64_t eventsProcessed = 0;
        uint64_t timeSteps = 0;
        uint64_t settleIterations = 0;
        uint64_t settleNanoseconds = 0;
        uint64_t pendingEvents = 0;
        /** Duração da MAIOR chamada individual de settleUntilStableLocked(), não a soma acumulada
         * (settleNanoseconds acima). Adicionado 2026-07-27 (.spec 32.5.18) -- diagnosticar se uma
         * ÚNICA chamada de settle segurando m_mutex por muito tempo (circuito lento pra convergir)
         * é a causa dos saltos de ~0,7-1,1s de tempo virtual observados do lado QEMU logo antes do
         * watchdog do TIMER_GROUP1 expirar genuinamente. */
        uint64_t maxSettleNanoseconds = 0;
        /** m_nowNs (tempo virtual do Scheduler) no INÍCIO da chamada de settle que produziu
         * maxSettleNanoseconds acima. Adicionado 2026-07-27 (.spec 32.5.19) -- correlacionar esse
         * settle mais lento com saltos de tempo virtual/waits do lado QEMU exige saber ONDE na
         * timeline ele ocorreu, não só quanto durou. */
        uint64_t maxSettleAtNowNs = 0;
        /** Ver m_advanceLimitWaitCount/m_advanceLimitWaitNanoseconds. */
        uint64_t advanceLimitWaitCount = 0;
        uint64_t advanceLimitWaitNanoseconds = 0;
        /** Tempo de parede dormindo no pacing de tempo real (à frente do relógio) e, no lockstep,
         * parado sem trabalho esperando o guest publicar um instante adiante. */
        uint64_t pacingSleepNanoseconds = 0;
        uint64_t lockstepIdleWaitNanoseconds = 0;
    };
    /** `integrating`: algum estado do circuito ou dos sinais é integrado no tempo (o erro do passo existe). Sem
     * nenhum, o passo só acompanha os eventos. */
    struct TimeStepDecision { bool accept = true; double errorRatio = 0.0; bool integrating = true; };
    using SettleStepFn = std::function<bool()>;
    using EventCallback = EventQueue::Callback;
    using TimeStepBeginFn = std::function<void(uint64_t, uint64_t)>;
    using TimeStepCommitFn = std::function<TimeStepDecision(uint64_t, uint64_t, bool)>;
    using StableStepFn = std::function<void(uint64_t)>;
    /** Redesign de concorrência 2026-07-19 (ver .claude/plans/idempotent-floating-cat.md) -- chamado
     * pela thread do Scheduler em TRÊS pontos seguros: dentro de `settleUntilStableLocked()` (antes
     * do laço e a cada iteração dele, cobrindo tanto "settle rápido" quanto "settle que nunca
     * converge", mesmo raciocínio já usado pelo check de `m_stopRequested` logo abaixo) e no início
     * do ramo pausado de `start()` (uma simulação pausada continua com a worker viva, só parada de
     * avançar tempo -- sem drenar ali, editar uma propriedade com a simulação pausada travaria pra
     * sempre esperando uma iteração de settle que não vai acontecer). Nunca chamado pela thread de
     * IPC. Drena a fila de comandos externa (`SimulationSession::CommandQueue`) e aplica cada um.
     * `Scheduler` não sabe o que é um "comando" nem depende de `SimulationSession` -- só chama o
     * callback, mantendo a mesma separação de responsabilidades de `SettleStepFn`/`StableStepFn`.
     * IMPORTANTE: nada disto ajuda quando a worker não existe (antes do primeiro `start()`, ou
     * depois de `stop()`) -- nesse caso `SimulationSession::enqueueCommand` detecta `!isRunning()` e
     * aplica o comando direto na thread de IPC (seguro: sem worker, não há com quem competir). */
    using CommandDrainFn = std::function<void()>;
    /** Predicado companheiro de `CommandDrainFn` -- usado SÓ pra decidir se a worker deve continuar
     * ociosa/pausada ou acordar (ver `m_wake.wait(lock, predicate)` em `start()`). Sem isto, um
     * comando chegando enquanto a worker está parked (ociosa ou pausada) ficaria esperando o próximo
     * evento/dirty "de verdade" pra ser notado, o que pode nunca acontecer numa simulação pausada. */
    using CommandPendingFn = std::function<bool()>;
    /** Retorna a posição de referência (ns, na timeline deste Scheduler) do participante mais
     * lento a acompanhar -- `nullopt` = "sem referência agora" (ninguém a acompanhar). Mesma
     * categoria de hook que CommandDrainFn/CommandPendingFn: o Scheduler não sabe o que preenche
     * este valor (um MCU mais lento, ou qualquer outro participante futuro), só usa como TETO
     * ABSOLUTO sobre até onde `m_nowNs` pode avançar nesta iteração -- a folga permitida acima
     * dessa posição é calculada aqui dentro (ver `m_pacingQuantumNs`/uso em `start()`), não somada
     * por quem preenche o hook. Chamada pela própria thread do Scheduler, uma vez por ciclo,
     * incondicionalmente (mesmo com `realTimeRate()==0`/ilimitado -- isto é uma garantia de
     * corretude, não um modo de pacing). Achado 2026-07-23: o solver elétrico tem um "tique"
     * próprio via `setMaximumTimeStepNs()`, independente de qualquer MCU -- por isso ele corre à
     * frente de um MCU emulado mais lento (QEMU/-icount gargalado pela vazão real de instruções do
     * host) em vez de esperar por ele. Substituiu um design anterior (`PacingRateLimitFn`, um
     * multiplicador de taxa alimentado por uma razão suavizada por EMA) que falhou em teste ao vivo
     * duas vezes: a própria medição de taxa interferia na cadência de amostragem (desacelerar fazia
     * o laço dormir mais, amostrando com menos frequência e mais ruído, subestimando a taxa real do
     * MCU -- um ciclo de realimentação estrutural). Um teto de POSIÇÃO absoluta não tem esse
     * problema: é uma comparação direta entre dois valores, sem janela nem suavização nenhuma. */
    using AdvanceLimitFn = std::function<std::optional<uint64_t>()>;
    using BeforeExecutionFn = std::function<void()>;
    /** Lockstep exato: posição que um artefato com relógio contado por instrução (QEMU -icount)
     * provou ter alcançado. Diferente de `AdvanceLimitFn`, é um teto SEM folga -- o Core nunca passa
     * do instante do guest, então nenhuma escrita dele chega no passado do Core. Com valor maior que
     * `nowNs()`, o Core avança até ele mesmo sem evento na fila (o artefato pode estar parado
     * esperando o Core chegar lá); o pacing de tempo real continua valendo. */
    using ExactAdvanceLimitFn = std::function<std::optional<uint64_t>()>;
    /** Chamado pela worker, sem `m_mutex`, ao fim de cada ciclo: `nowNs` e o instante do próximo
     * evento da fila (`UINT64_MAX` se vazia). Base do lockstep exato (ver
     * McuComponent::publishLockstepTime). */
    using TimeSettledFn = std::function<void(uint64_t nowNs, uint64_t nextEventNs, uint64_t nextHardEventNs)>;

    Scheduler(size_t componentCapacity, SettleStepFn settleStep)
        : m_dirty(componentCapacity), m_pendingDirty(componentCapacity),
          m_settleStep(std::move(settleStep)) {}

    /** O callback do evento em curso diz que não mudou nada que o circuito ou os sinais vejam (ex.: o guest
     * escreveu um registrador de configuração). Num temporizador o passo de tempo em curso nem é cortado: ele
     * continua aberto até algo mudar de fato, até o tamanho máximo ou até o alvo. Num evento avulso só o passo
     * adaptativo continua de onde estava. Só de dentro do callback. */
    void noteQuietEvent() { m_quietEvent = true; }

    /** Um despertar que o dono rearma à vontade (os módulos de um MCU, o poll do transporte): o callback é
     * alocado uma vez e um prazo substituído sai da fila, em vez de virar um evento vencido que custa um passo
     * da simulação. Criar não toca o Scheduler; ele pode ser armado até depois de o dono o soltar (o callback
     * precisa se proteger disso, como o de qualquer evento). */
    using Timer = EventQueue::Timer;
    using BeforeEventFn = std::function<void(uint64_t,const Timer*)>;
    using BeforeEventFailureFn = std::function<void(std::exception_ptr)>;
    /** Install before execution, like the other owner hooks. Runs outside
     * m_mutex at the event's current monotonic Core instant, BEFORE its callback
     * or component-only dirty work can touch accepted models. Timer identity
     * lets a participant recognize its own settled completion. No callbacks
     * are skipped, including quiet observers. A throw prevents the event's
     * action and propagates unless an optional failure handler is installed.
     * With a handler, pause first, deliver the original exception outside
     * m_mutex and skip the action. The handler must not throw or resume; it
     * owns cleanup of live native tokens. The popped event is never retried.
     * This is NOT a lease on producers, permission for future-time acceptance,
     * or a barrier for solver hooks/raw access outside the event queue. */
    void setBeforeEventCallback(BeforeEventFn callback,BeforeEventFailureFn failure={}) {
        m_inputDomain.invalidateKind(InputDomain::Kind::OtherInput);
        m_beforeEvent=std::move(callback);
        m_beforeEventFailure=std::move(failure);
    }
    static constexpr uint64_t kTimerOff = std::numeric_limits<uint64_t>::max();
    static std::shared_ptr<Timer> makeTimer(EventCallback callback) { return std::make_shared<Timer>(std::move(callback)); }
    /** Kept in the normal FIFO queue until the current transient step is
     * accepted, converged and its stable callback has published sensors.
     * Same-time ordinary inputs run first; settled timers retain their mutual
     * FIFO order. Runs without m_mutex, at most one per accepted pass. Timers
     * survive pause and are removed by reset like ordinary timers. */
    static std::shared_ptr<Timer> makeSettledTimer(EventCallback callback) {
        return std::make_shared<Timer>(std::move(callback),true);
    }
    /** Experimental owner-only rollback fence, available only inside a settled
     * timer callback. Register BEFORE opening private CPU state. The callback
     * must not publish that state, call observers, or mutate accepted inputs.
     * Rollback runs outside m_mutex before the timer returns to the Scheduler,
     * including exceptional exits. This grants no future-time acceptance.
     * A throwing rollback retains the fence and prevents further execution;
     * its owner must retry rollbackSpeculation before destroying captured data.
     * Only one fence is allowed. Tokens remain unique across reset(). */
    /** Optional interrupt runs at most once, on a foreign event/timer
     * producer after releasing m_mutex. Use thread-safe cancellation and
     * metadata operations only; own captures and never wait for the owner.
     * Rollback disarms it and waits for borrowed invocations outside m_mutex.
     * Other ingress paths still require bounded polling of the frontier. */
    uint64_t guardSpeculation(std::function<void()> rollback,std::function<void()> interrupt = {});
    void rollbackSpeculation(uint64_t token);
    enum SpeculationChange : uint32_t {
        SpeculationQueueChanged = 1u << 0,
        SpeculationWorkArrived = 1u << 1,
        SpeculationDirty = 1u << 2,
        SpeculationInterrupted = 1u << 3,
        SpeculationOwnerTaskPending = 1u << 4,
        SpeculationTimeChanged = 1u << 5,
        SpeculationResetChanged = 1u << 6,
        SpeculationAdvanceLimitChanged = 1u << 7,
        SpeculationRevisionExhausted = 1u << 8,
        SpeculationInterruptRequested = 1u << 9,
        SpeculationInterruptFailed = 1u << 10,
        SpeculationAccessRequested = 1u << 11,
        SpeculationInputsChanged = 1u << 12,
    };
    struct SpeculationFrontier {
        uint64_t token = 0;
        uint64_t openedNs = 0;
        uint64_t deadlineNs = 0; // first boundary; grants still require admission
        uint32_t changes = 0;  // sticky for the lifetime of this fence
        bool invalidated() const { return changes != 0; }
    };
    /** Owner-only observation of a live fence. Caps the requested horizon at
     * EVERY queued event, including quiet observers; later queries cannot
     * extend it. Detects Scheduler ingress, not arbitrary board/RAM writers.
     * An unchanged result is a point-in-time observation, NOT an atomic
     * acceptance lease or permission to skip solver/producer callbacks.
     * No work or native callback is executed by this query. */
    SpeculationFrontier speculationFrontier(uint64_t token,uint64_t requestedDeadlineNs);
    class SpeculationPoll {
    public:
        SpeculationPoll() = default;
        /** Atomic read only; does not access Scheduler or native state.
         * Empty and retired tickets are cancelled. A false result grants
         * no acceptance and does not replace the full frontier query. */
        bool cancelled() const { return !m_flag || m_flag->load(std::memory_order_acquire); }
    private:
        friend class Scheduler;
        explicit SpeculationPoll(std::shared_ptr<const std::atomic<bool>> flag):m_flag(std::move(flag)) {}
        std::shared_ptr<const std::atomic<bool>> m_flag;
    };
    /** Create on the live fence's owner, then copy/read on any thread.
     * Scheduler notifications only set a bit, even under m_mutex. Native
     * runners must bound each quantum before polling. Tickets stay cancelled
     * after a rollback attempt, even if restoration must be retried. */
    SpeculationPoll speculationPoll(uint64_t token);
    /** Opt-in gate for synchronized/trySynchronized access to accepted state.
     * Arm on the live owner BEFORE mutating private CPU/RAM, with an active
     * poll ticket. A foreign accessor cancels that ticket; blocking access
     * requests the optional native interrupt outside m_mutex and waits until
     * owner rollback completes; try access only cancels and returns no value.
     * Owner access during the probe refuses (never restore inside native run).
     * The rollback owner may use these locks while restoring. Failure wakes
     * readers with an exception and keeps the gate closed until retry succeeds.
     * Borrowed views must not escape the protected callback. This does NOT
     * reserve other board locks/raw buffers or authorize future acceptance. */
    void reserveSpeculationAccess(uint64_t token);
    /** Read-only barrier for owner-serialized borrowed-memory devices. Unlike
     * a cancelled poll ticket, unavailable stays true throughout restoration,
     * including a failed attempt. It never waits or takes the Core mutex.
     * This is NOT a lease: devices must retain their existing owner protocol. */
    using AcceptedAccessView=simulation::AcceptedAccessView;
    AcceptedAccessView acceptedAccessView() const noexcept {return AcceptedAccessView(m_borrowedAccessBlocked);}
    /** Issue only after reservation. Pass explicitly to private CPU operations;
     * never expose to board callbacks or accepted observers. */
    AcceptedAccessPermit speculationAccessPermit(uint64_t token);
    /** Pure metadata preparation before opening a fence, on the settled owner
     * under the Core mutex. May inspect locked accepted models and publish
     * their proven input intervals; never run native APIs or mutate models.
     * Install before start, like the other owner hooks. */
    void setSpeculationInputsCallback(std::function<void(uint64_t)> callback) {
        m_inputDomain.invalidateKind(InputDomain::Kind::AcceptedInputs);m_prepareSpeculationInputs=std::move(callback);
    }
    /** Producer declarations are unknown until published. All actual input
     * mutations retain the existing Core/owner serialization: invalidate
     * BEFORE mutation, publish AFTER acceptance. The handle never calls the
     * native CPU, including when used under accepted-step/component locks. */
    InputDomain::Producer registerInputProducer(InputDomain::Kind kind) { return m_inputDomain.registerProducer(kind); }
    struct SpeculationInputWindow {
        SpeculationFrontier frontier;
        InputDomain::Snapshot inputs;
    };
    /** Global Core frontier for a bounded normal execution quantum. It is
     * available only on the live Scheduler owner, includes the earliest
     * queued event and every active producer/hook kind, and owns a revocable
     * InputDomain lease. It does not cover unregistered writers, which must
     * remain in the unit-step fallback. */
    struct AcceptedExecutionWindow {
        uint64_t openedNs=0,deadlineNs=0;
        InputDomain::Snapshot inputs;
        InputDomain::Lease lease;
        // Diagnostic reasons for a window shorter than requested. Multiple
        // bits may be set when independent frontiers share the same edge.
        uint32_t capReasons=0;
        // Dirty component for a component event, or origin component for an
        // attributed callback; callback origin never dirties the component.
        uint32_t loudEventComponent=EventQueue::kNone;
        EventQueue::Origin loudEventOrigin=EventQueue::Origin::ScheduleAt;
        bool loudEventIsTimer=false,loudEventIsHard=false,loudEventAfterSettled=false;
        explicit operator bool() const noexcept {return static_cast<bool>(lease) && !lease.cancelled();}
    };
    enum AcceptedExecutionWindowCap : uint32_t {
        WindowCapQueuedEvent=1u<<0,
        WindowCapRunUntil=1u<<1,
        WindowCapMaximumStep=1u<<2,
        WindowCapPacingLimit=1u<<3,
        WindowCapExactLimit=1u<<4,
        WindowCapConsumer=1u<<5,
        WindowCapProducer=1u<<6,
        WindowCapQuietEvent=1u<<7,
    };
    AcceptedExecutionWindow reserveExecutionWindow(uint64_t requestedDeadlineNs,std::function<void()> interrupt={});
    /** Publish an event produced by the owner while it holds a validated
     * execution lease. This avoids re-locking the InputDomain on the hot path;
     * the event must stay within the lease's already-reserved horizon. */
    void scheduleAtInWindow(const InputDomain::Lease&,uint64_t timeNs,EventCallback callback,
                            LockstepSync sync=LockstepSync::Soft);
    /** Inspect the declared domain of a reserved private probe. Requires its
     * owner, poll ticket and accepted-state access gate. Native CPU/memory
     * coverage is mandatory; active Scheduler hooks add required kinds.
     * Unknown, stale, missing or revoked producers refuse a positive window.
     * Every queued event, including quiet observers, caps the deadline.
     * This is NOT future-time acceptance or proof about unregistered writers.
     * Source changes cancel the poll flag without running interrupt callbacks;
     * private native quanta must remain bounded before checking that flag. */
    SpeculationInputWindow speculationInputWindow(uint64_t token,uint64_t requestedDeadlineNs);
    /** Retire a private probe at the ALREADY accepted current instant. The
     * caller must certify its CPU/RAM result belongs to acceptedNs; this API
     * never advances time or certifies a future-input domain. Requires the
     * live owner, poll ticket and accepted-state access reservation.
     * Join/disarm borrowed interrupts, then revalidate ingress under m_mutex.
     * False leaves the rollback fence/gate live and cancels its ticket; the
     * owner must roll back, not continue the private run. An exception from
     * commit also keeps restoration mandatory. commit runs under m_mutex,
     * must not call Scheduler/observers, and must leave private state abortable
     * on false/throw. A true result must need no further fallible work.
     * Validation linearizes before later queued notifications/producers;
     * observers are admitted only after successful retirement. */
    bool commitSpeculationAt(uint64_t token,uint64_t acceptedNs,const std::function<bool()>& commit);
    /** Keep a private probe fenced while the ordinary Scheduler advances to a
     * strictly future accepted boundary. The requested boundary must fit in
     * the already closed input window and precede every queued event. The
     * commit runs after Core/solver acceptance at that exact instant; any new
     * input, event, pause or other frontier change rolls the probe back before
     * processing further work. Producers and the poll ticket remain authoritative. */
    bool deferSpeculationCommitAt(uint64_t token,uint64_t acceptedNs,std::function<bool()> commit);
    /** Arma no instante `timeNs` (kTimerOff desarma). Quem decide o prazo sob o próprio mutex e só depois chama
     * aqui numera as decisões em `version`: uma mais velha que chegue atrasada não desfaz a mais nova. O callback
     * já retirado da fila por outra thread ainda roda: o dono confere o prazo dele. */
    /** O proximo evento que pode chegar a uma entrada de MCU (sem os LockstepSync::Quiet), como a fila estava no ultimo
     * publishQueueLocked(). */
    uint64_t nextLoudEventSnapshotNs() const { return m_nextLoudEventSnapshotNs.load(std::memory_order_acquire); }
    /** Includes quiet observers. A caller eliding a same-time callback must
     * preserve their FIFO position, even when they cannot affect MCU inputs. */
    uint64_t nextEventSnapshotNs() const { return m_nextEventSnapshotNs.load(std::memory_order_acquire); }
    bool nextEventIsTimerSnapshot() const { return m_nextEventIsTimerSnapshot.load(std::memory_order_acquire); }
    uint64_t nextQueuedTimerTimeNs() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_events.nextTimerTimeNs();
    }
    void setTimer(const std::shared_ptr<Timer>& timer, uint64_t timeNs, LockstepSync sync, uint64_t version) {
        EventIngressGuard ingress(m_pendingEventIngress);
        m_inputDomain.revokeLeases();
        bool armed;
        bool accepted;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            accepted = version >= timer->m_version;
            armed = setTimerUnlocked(timer, timeNs, sync, version);
        }
        if (armed) signalWorkAvailable();
        if (accepted) interruptSpeculation();
    }
    /** O mesmo, com m_mutex já tomado (ver scheduleEventUnlocked). */
    bool setTimerUnlocked(const std::shared_ptr<Timer>& timer, uint64_t timeNs, LockstepSync sync, uint64_t version) {
        if(const auto leaseDeadline=m_inputDomain.ownerLeaseDeadline()) {
            if(timeNs!=kTimerOff && timeNs>*leaseDeadline)
                throw std::logic_error("owner event exceeds accepted execution lease");
        } else m_inputDomain.revokeLeases();
        if (version < timer->m_version) return false;
        timer->m_version = version;
        m_events.set(timer, timeNs, sync == LockstepSync::Hard, sync == LockstepSync::Quiet);
        publishQueueLocked();
        return timeNs != kTimerOff;
    }

    void setTimeStepCallbacks(TimeStepBeginFn begin, TimeStepCommitFn commit) {
        m_inputDomain.invalidateKind(InputDomain::Kind::StepBegin);
        m_inputDomain.invalidateKind(InputDomain::Kind::StepCommit);
        m_beginTimeStep = std::move(begin);
        m_commitTimeStep = std::move(commit);
    }
    void setStableStepCallback(StableStepFn callback) { m_inputDomain.invalidateKind(InputDomain::Kind::StableStep);m_stableStep = std::move(callback); }
    /** Reconcile models against accepted electrical inputs before publishing.
     * Runs under the Scheduler mutex; may insert into dirtySet(), never call a CPU.
     * Repeated after settling resulting outputs until the coupled system is quiet. */
    void setAcceptedInputsCallback(StableStepFn callback) { m_inputDomain.invalidateKind(InputDomain::Kind::AcceptedInputs);m_acceptedInputs = std::move(callback); }
    /** Chamado pela worker, com m_mutex, quando ela vai parar de avançar (pausa, nada a fazer, fim): o que o
     * cliente deixou para publicar depois (ver SimulationSession::publishSnapshot) sai aqui. */
    void setRestCallback(std::function<void()> callback) { m_inputDomain.invalidateKind(InputDomain::Kind::Rest);m_rest = std::move(callback); }
    void setCommandDrainCallback(CommandDrainFn callback) { m_inputDomain.invalidateKind(InputDomain::Kind::Commands);m_commandDrain = std::move(callback); }
    void setCommandPendingCallback(CommandPendingFn callback) { m_inputDomain.invalidateKind(InputDomain::Kind::Commands);m_commandPending = std::move(callback); }
    void setAdvanceLimitCallback(AdvanceLimitFn callback) { m_inputDomain.invalidateKind(InputDomain::Kind::AdvanceLimits);m_advanceLimit = std::move(callback); }
    void setBeforeExecutionCallback(BeforeExecutionFn callback) {
        m_inputDomain.invalidateKind(InputDomain::Kind::BeforeExecution);
        m_beforeExecution = std::move(callback);
        m_beforeExecutionPending.store(static_cast<bool>(m_beforeExecution),std::memory_order_release);
    }
    void setExactAdvanceLimitCallback(ExactAdvanceLimitFn callback) { m_inputDomain.invalidateKind(InputDomain::Kind::AdvanceLimits);m_exactAdvanceLimit = std::move(callback); }
    /** Owner-thread consumer deadline, with no pacing lead. Install before start;
     * changed credits wake the worker through notifyAdvanceLimitChanged(). A
     * smaller deadline never rewinds completed work or revokes an artifact grant. */
    void setConsumerAdvanceLimitCallback(ExactAdvanceLimitFn callback) {
        m_inputDomain.invalidateKind(InputDomain::Kind::AdvanceLimits);
        m_consumerAdvanceLimit = std::move(callback);
        m_consumerAdvanceSnapshotNs.store(UINT64_MAX,std::memory_order_release);
        if(m_consumerAdvanceLimit) refreshConsumerAdvanceLimit();
    }
    uint64_t consumerAdvanceLimitNs() const { return m_consumerAdvanceSnapshotNs.load(std::memory_order_acquire); }
    /** Invalidate and drain execution windows before changing state read by an
     * advance-limit callback. Do not hold locks needed by the leased executor. */
    template<class Fn>
    decltype(auto) mutateAdvanceLimit(Fn&& mutate) {
        std::unique_lock mutationLock(m_advanceLimitMutationMutex);
        try {
            m_advanceLimitGeneration.fetch_add(1,std::memory_order_acq_rel);
            m_inputDomain.revokeLeases();
            cancelSpeculationPoll();
            if constexpr(std::is_void_v<std::invoke_result_t<Fn>>) {
                std::invoke(std::forward<Fn>(mutate));
                mutationLock.unlock();
                wakeAdvanceLimitWaiters();
            } else {
                decltype(auto) result=std::invoke(std::forward<Fn>(mutate));
                mutationLock.unlock();
                wakeAdvanceLimitWaiters();
                return result;
            }
        } catch(...) {
            if(mutationLock.owns_lock())mutationLock.unlock();
            wakeAdvanceLimitWaiters();
            throw;
        }
    }
    void setTimeSettledCallback(TimeSettledFn callback) { m_inputDomain.invalidateKind(InputDomain::Kind::TimeSettled);m_timeSettled = std::move(callback); }
    /** O QEMU em lockstep, visto pela worker (sem m_mutex). `service` entrega ou agenda o que ele publicou;
     * `news` diz se há algo que service() ainda não viu; `watch(true)` avisa que a worker olha news() antes de
     * dormir (ele não precisa tocar a campainha), `watch(false)` que ela vai dormir. */
    struct ArtifactPort {
        std::function<void()> service;
        std::function<bool()> news;
        std::function<void(bool)> watch;
        /** Algum QEMU pode parar esperando uma resposta que não depende do relógio (LASEC_AT_I2C_EARLY): só então o sono
         * do ritmo de tempo real acorda com a campainha. */
        std::function<bool()> urgent;
        /** LQEMU P5 (docs/85, etapa 4): o MCU roda nesta thread, como fibra. Onde a worker esperaria o QEMU, ela o executa
         * até ele devolver a vez. Vazio: o QEMU roda sozinho (processo ou thread próprios). Devolve true se executou algum. */
        std::function<bool()> drive;
    };
    void setArtifactPort(ArtifactPort port) { m_inputDomain.invalidateKind(InputDomain::Kind::Artifact);m_artifact = std::move(port); }
    /** A campainha do QEMU tocou: acorda a worker, sem marcar ninguém dirty. `urgent`: também do sono do ritmo de tempo
     * real, em lockstep -- o QEMU pode estar parado só esperando uma resposta que não depende do relógio
     * (LASEC_AT_I2C_EARLY). */
    void notifyArtifactNews(bool urgent = false) {
        // Artifact producers are external to the accepted-step ledger. Stop a
        // live CPU quantum before publishing their new work; Scheduler events
        // remain the timestamp boundary after the quantum exits.
        m_artifactIngressGeneration.fetch_add(1,std::memory_order_acq_rel);
        m_inputDomain.interruptLeases();
        if (urgent) m_artifactNewsGeneration.fetch_add(1, std::memory_order_seq_cst);
        signalWorkAvailable();
    }
    /** Acorda a worker se ela estiver parked (ociosa ou pausada) depois que a thread de IPC publica
     * um comando. Usa um contador atômico, não condition_variable: `atomic::wait(valor)` verifica o
     * valor como parte do próprio protocolo de espera, portanto um notify ocorrido entre a última
     * inspeção da fila e o bloqueio de baixo nível não pode ser perdido (ver .spec 32.5.22). */
    void notifyCommandPending() {
        EventIngressGuard ingress(m_pendingEventIngress);
        m_inputDomain.interruptLeases();signalWorkAvailable();
    }
    /** Acorda a worker se ela estiver esperando o `AdvanceLimitFn` avançar (ver ramo "sem espaço pra
     * avançar" em `start()`) -- chamada por quem preenche o hook assim que a posição de referência
     * realmente muda (ex.: `McuComponent::pollStepLocked()`, logo após avançar
     * `m_latestVirtualTimePs`).
     *
     * Bug real corrigido (achado por instrumentação, sessão de investigação de desempenho I2C):
     * antes desta correção o predicado de `wait_for()` em `start()` só checava `!m_running`/
     * `m_paused` -- nenhuma condição relacionada a "a posição de referência avançou" -- então este
     * `notify_all()` acordava a thread, o predicado reavaliava falso (ainda rodando, não pausado) e
     * ela voltava a dormir até o timeout de 5ms INTEIRO se esgotar, sempre, não só numa corrida rara.
     * Sob I2C bit-banged a 400kHz (milhares de avanços pequenos de posição por frame), isso custava
     * 5ms REAIS por avanço -- centenas de vezes por frame, segundos por frame. `m_advanceLimitGeneration`
     * é o mesmo padrão de contador que `m_workGeneration`/`signalWorkAvailable()` já usa (documentado
     * ali como necessário justamente pra eliminar essa classe de wakeup perdido): incrementado aqui,
     * conferido pelo predicado -- agora um notify de verdade acorda a espera quase imediatamente, e o
     * timeout de 5ms volta a ser só uma rede de segurança, não o caminho comum. */
    void notifyAdvanceLimitChanged() {
        // The limit value is sampled while reserving a window. A change
        // revokes that snapshot before another guest quantum may use it.
        m_advanceLimitGeneration.fetch_add(1, std::memory_order_release);
        m_inputDomain.interruptLeases();
        cancelSpeculationPoll();
        wakeAdvanceLimitWaiters();
    }
    void wakeAdvanceLimitWaiters() {
        if (isCurrentThreadWorker()) return;
        // Passar pelo mutex fecha a janela entre o predicado da worker (avaliado com ele travado)
        // e o bloqueio: sem isto o notify podia cair nela e a espera de pacing durava o quantum
        // inteiro, com o QEMU esperando a fila drenar. Nenhuma espera chama isto com ele travado.
        { std::lock_guard<std::mutex> pacingLock(m_pacingMutex); }
        m_pacingWake.notify_all();
    }
    void setMaximumTimeStepNs(uint64_t ns) {
        EventIngressGuard ingress(m_pendingEventIngress);
        m_maximumTimeStepNs.store(ns,std::memory_order_relaxed);
        m_inputDomain.interruptLeases();
    }
    uint64_t maximumTimeStepNs() const { return m_maximumTimeStepNs.load(std::memory_order_relaxed); }
    void configureAdaptiveTimeStep(uint64_t initialNs, uint64_t minimumNs, bool adaptive) {
        m_currentTimeStepNs = initialNs;
        m_minimumTimeStepNs = minimumNs;
        m_adaptiveTimeStep = adaptive;
    }

    ~Scheduler() { stop();m_inputDomain.close();m_borrowedAccessBlocked->store(AcceptedAccessView::Retired,std::memory_order_release); }

    void markDirty(uint32_t componentIndex) {
        EventIngressGuard ingress(m_pendingEventIngress);
        if(m_inputDomain.activeLeaseCount()) {
            const auto ownerLease=m_inputDomain.ownerLeaseDeadline();
            if(!ownerLease)m_inputDomain.revokeLeases();
        }
        // Caminho comum: publica direto sob o mutex do Scheduler, preservando a mesma sincronização
        // do condition_variable que sempre existiu. Se uma iteração elétrica longa já monopoliza
        // esse mutex, não bloqueia a thread produtora (em especial o poll da arena QEMU): desvia a
        // marcação para m_pendingDirty, cujo mutex só protege uma inserção O(1). Como try_lock()
        // só falha enquanto outra thread segura m_mutex, a worker não pode estar dormindo na janela
        // vulnerável a notify perdido; antes de qualquer espera ela incorpora a fila pendente.
        std::unique_lock<std::mutex> schedulerLock(m_mutex, std::try_to_lock);
        if (schedulerLock.owns_lock()) {
            m_dirty.insert(componentIndex);
        } else {
            std::lock_guard<std::mutex> pendingLock(m_pendingDirtyMutex);
            m_pendingDirty.insert(componentIndex);
            m_hasPendingDirty.store(true, std::memory_order_release);
        }
        signalWorkAvailable();
        interruptSpeculation();
    }

    /** `sync`: ver LockstepSync -- o padrão Soft serve a todo componente do circuito; só o MCU pede Hard. */
    void scheduleAt(uint64_t timeNs, uint32_t componentIndex, LockstepSync sync = LockstepSync::Soft);
    void scheduleAt(uint64_t timeNs, EventCallback callback, LockstepSync sync = LockstepSync::Soft);
    void scheduleAtFromComponent(uint64_t timeNs,uint32_t sourceComponentIndex,EventCallback callback,
                                 LockstepSync sync=LockstepSync::Soft);
    void scheduleAtInWindowFromComponent(const InputDomain::Lease&,uint64_t timeNs,uint32_t sourceComponentIndex,
                                         EventCallback callback,LockstepSync sync=LockstepSync::Soft);
    void scheduleEvent(uint64_t delayNs, uint32_t componentIndex, LockstepSync sync = LockstepSync::Soft);
    void scheduleEvent(uint64_t delayNs, EventCallback callback, LockstepSync sync = LockstepSync::Soft);

    bool dirty(uint32_t componentIndex) const;
    size_t dirtyCount() const;
    size_t pendingEventCount() const;
    void setProfilingEnabled(bool enabled) { m_profilingEnabled.store(enabled, std::memory_order_relaxed); }
    bool profilingEnabled() const { return m_profilingEnabled.load(std::memory_order_relaxed); }
    void resetMetrics() {
        m_eventsProcessed.store(0, std::memory_order_relaxed);
        m_timeSteps.store(0, std::memory_order_relaxed);
        m_settleIterations.store(0, std::memory_order_relaxed);
        m_settleNanoseconds.store(0, std::memory_order_relaxed);
        m_maxSettleNanoseconds.store(0, std::memory_order_relaxed);
        m_maxSettleAtNowNs.store(0, std::memory_order_relaxed);
        m_advanceLimitWaitCount.store(0, std::memory_order_relaxed);
        m_advanceLimitWaitNanoseconds.store(0, std::memory_order_relaxed);
        m_pacingSleepNanoseconds.store(0, std::memory_order_relaxed);
        m_lockstepIdleWaitNanoseconds.store(0, std::memory_order_relaxed);
    }
    MetricsSnapshot metrics() const {
        return {m_profilingEnabled.load(std::memory_order_relaxed),
                m_eventsProcessed.load(std::memory_order_relaxed),
                m_timeSteps.load(std::memory_order_relaxed),
                m_settleIterations.load(std::memory_order_relaxed),
                m_settleNanoseconds.load(std::memory_order_relaxed),
                m_pendingEventSnapshot.load(std::memory_order_relaxed),
                m_maxSettleNanoseconds.load(std::memory_order_relaxed),
                m_maxSettleAtNowNs.load(std::memory_order_relaxed),
                m_advanceLimitWaitCount.load(std::memory_order_relaxed),
                m_advanceLimitWaitNanoseconds.load(std::memory_order_relaxed),
                m_pacingSleepNanoseconds.load(std::memory_order_relaxed),
                m_lockstepIdleWaitNanoseconds.load(std::memory_order_relaxed)};
    }
    /** Snapshot lock-free: telemetry must never queue ahead of a stop IPC request. */
    uint64_t nowNs() const { return m_nowSnapshotNs.load(std::memory_order_acquire); }
    /** Incrementada somente quando reset() descarta a fila inteira de callbacks. */
    uint64_t resetGeneration() const { return m_resetGeneration.load(std::memory_order_acquire); }
    template <class Fn> decltype(auto) synchronized(Fn&& fn) const {
        // Achado 2026-09-29 (core_bootstrap T4i/T4j intermitentes): o mutex do Windows não é
        // justo, e a worker solta e retoma m_mutex a cada ciclo; quem esperava aqui podia ficar
        // segundos na fila (1,4-5,5 s medidos). O contador pede à worker que ceda a vez no início
        // do próximo ciclo (ver start()).
        m_externalLockWaiters.fetch_add(1, std::memory_order_seq_cst);
        std::unique_lock<std::mutex> lock(m_mutex);
        try {
            if (m_speculationAccessReserved) const_cast<Scheduler*>(this)->admitSpeculationAccessLocked(lock,true);
        } catch (...) {
            m_externalLockWaiters.fetch_sub(1, std::memory_order_release);
            throw;
        }
        m_externalLockWaiters.fetch_sub(1, std::memory_order_release);
        return std::forward<Fn>(fn)();
    }
    template <class Fn>
    auto trySynchronized(Fn&& fn) const -> std::optional<std::invoke_result_t<Fn>> {
        std::unique_lock<std::mutex> lock(m_mutex, std::try_to_lock);
        if (!lock.owns_lock()) return std::nullopt;
        if (m_speculationAccessReserved && !const_cast<Scheduler*>(this)->admitSpeculationAccessLocked(lock,false)) return std::nullopt;
        std::optional<std::invoke_result_t<Fn>> result;
        result.emplace(std::invoke(std::forward<Fn>(fn)));
        return result;
    }

    // Direct access is only safe from the scheduler-owned settle callback or single-threaded tests.
    SparseSet<uint32_t>& dirtySet() { return m_dirty; }

    /** Mesmo valor de `nowNs()`, sem tomar `m_mutex` -- chamar SÓ de dentro do callback de settle
     * (que já roda com o mutex tomado pelo Scheduler, ver settleUntilStableLocked()); chamar
     * `nowNs()` de lá faria dead-lock no mesmo `std::mutex` não-reentrante. Mesma categoria de
     * `dirtySet()` acima. */
    uint64_t nowNsUnlocked() const { return m_nowNs; }
    bool lastSettleConvergedUnlocked() const { return m_lastSettleConverged; }

    /** Mesmo papel de `scheduleEvent(delayNs, callback)`, sem tomar `m_mutex` -- mesma categoria de
     * `nowNsUnlocked()`/`dirtySet()`: só chamar de dentro do callback de settle (stamp()/onEvent()
     * de um componente, incluindo NativeDeviceProxy -- ver hostScheduleEvent em PluginRuntime.cpp).
     * `callback` em si É invocado depois, fora dessa seção travada (ver
     * processNextEventLocked: unlock -> callback() -> lock), então ele pode chamar
     * `scheduleEvent`/`markDirty` normais sem medo -- só a ENFILEIRADA aqui precisa ser unlocked. */
    void scheduleEventUnlocked(uint64_t delayNs, EventCallback callback, LockstepSync sync = LockstepSync::Soft) {
        pushEventLocked(m_nowNs + delayNs, kNoComponent, std::move(callback), sync,false,
                        EventQueue::Origin::ScheduleEventUnlocked);
    }

    void start();
    /** Run an owner-affine setup/teardown task outside m_mutex, even paused
     * or held by consumers. Does not advance virtual time. The task owns its
     * data synchronization; graph commands still use the command queue.
     * Stop cancels pending tasks (their futures become broken promises). */
    std::future<void> submitOwnerTask(std::function<void()> action);
    // Owner-thread query: a CPU retry must yield before work which can
    // introduce accepted inputs, commands, pause or shutdown boundaries.
    bool cpuBoundaryPending() const {
        return m_ownerTaskPending.load(std::memory_order_acquire) ||
            m_stopRequested.load(std::memory_order_acquire) || m_paused.load(std::memory_order_acquire) ||
            (m_commandPending && m_commandPending()) || (m_artifact.news && m_artifact.news());
    }
    /** Owner task only, outside m_mutex and after borrowed execution contexts
     * have closed. Stop the execution/reset its queues, retaining this worker
     * for owner-affine services. Commands and owner tasks still drain; events
     * cannot run until start() or an explicit synchronous runUntil(). */
    void parkOwnerAndReset();
    void setFailNextStartForTesting(bool enabled) { m_failNextStartForTesting.store(enabled); }
    /** Prazo da espera "teto sem espaço para avançar" (5 ms em produção). Um teste que quer provar
     * que a espera termina pela notificação, e não pelo prazo, o alonga até o atraso de um wakeup
     * perdido ficar ordens de grandeza acima da latência de escalonamento do host. */
    void setAdvanceLimitWaitTimeoutForTesting(std::chrono::nanoseconds timeout) {
        m_advanceLimitWaitTimeoutNs.store(static_cast<uint64_t>(timeout.count()), std::memory_order_relaxed);
    }
    /** Pause/resume continuam lock-free para poder interromper um settle não convergente sem esperar
     * pelo mutex que esse mesmo settle segura. signalWorkAvailable() elimina a antiga janela de
     * wakeup perdido sem reintroduzir o deadlock (ver .spec 32.5.22). */
    void pause() {
        m_paused.store(true, std::memory_order_release);
        m_inputDomain.interruptLeases();
        signalWorkAvailable();
        m_pacingWake.notify_all();
    }
    void resume() {
        m_paused.store(false, std::memory_order_release);
        signalWorkAvailable();
    }
    void stop();
    /** Leitura pura -- usada por `Probe::pauseOnChange` em teste (confirma que `pause()` chamado de
     * dentro do próprio `stamp()` realmente registra) e por qualquer chamador externo que precise
     * saber o estado sem se inscrever em notificação nenhuma. */
    bool isPaused() const { return m_paused.load(); }
    bool hasOwnerWorker() const { return m_running.load(std::memory_order_acquire); }
    bool isRunning() const { return hasOwnerWorker() && !m_ownerParked.load(std::memory_order_acquire); }
    /** `true` quando chamado de dentro da própria thread do Scheduler (ex.: de dentro de
     * `onPollEvent()` do MCU, que roda como callback síncrono de `scheduleAt`). Usado por
     * `SimulationSession::enqueueCommand` pra aplicar o comando direto em vez de empurrar na fila e
     * bloquear em `future.get()` esperando a própria thread que está executando isto agora --
     * bug real de desempenho encontrado 2026-07-19 perfilando o Core ao vivo: `runViaCommandQueue`
     * aloca uma `std::promise` por chamada e sempre passa pela fila, mesmo quando quem chamou já é a
     * única thread que a drena, sem nenhum outro consumidor concorrente possível nesse caso. Só
     * setada no início da lambda de `start()`, antes de qualquer outro trabalho -- lida sem lock
     * porque `std::thread::id` é trivialmente copiável e só é escrita uma vez antes de `m_running`
     * virar visível para outras threads. */
    bool isCurrentThreadWorker() const {
        return hasOwnerWorker() && std::this_thread::get_id() == m_workerThreadId.load(std::memory_order_acquire);
    }
    void reset();
    void runUntil(uint64_t targetTimeNs);
    void step(uint64_t deltaNs);

    /** Duração mínima de cada ciclo de liquidação em tempo real (µs). 0 = ilimitado (default).
     * Thread-safe: lido pela thread do Scheduler, escrito pela thread de IPC. */
    void setTargetStepUs(uint64_t us) { m_targetStepUs.store(us, std::memory_order_relaxed); }
    uint64_t targetStepUs() const { return m_targetStepUs.load(std::memory_order_relaxed); }

    /** Limite de avanço virtual por tempo de parede. 1 = tempo real; 0 = ilimitado. A espera é
     * derivada do avanço realmente realizado em cada ciclo, portanto funciona com passo adaptativo
     * e não depende de frequência, quantidade de eventos ou um delay fixo. */
    void setRealTimeRate(double rate) {
        if (!std::isfinite(rate) || rate < 0.0) throw std::invalid_argument("realTimeRate invalido");
        {
            std::lock_guard<std::mutex> pacingLock(m_pacingMutex);
            m_realTimeRate.store(rate, std::memory_order_relaxed);
        }
        // A running worker may be sleeping until a deadline calculated with
        // the previous rate. Recompute that deadline at the next cycle.
        m_pacingWake.notify_all();
    }
    double realTimeRate() const { return m_realTimeRate.load(std::memory_order_relaxed); }
    /** Owning-thread predicate: false holds virtual advancement, independently of user pause.
     * Commands/readers remain serviceable; call notifyAdvanceLimitChanged after releasing a hold. */
    void setFlowControlCallback(std::function<bool()> callback) { m_inputDomain.invalidateKind(InputDomain::Kind::FlowControl);m_flowControl=std::move(callback); }
    bool flowControlWaiting() const { return m_flowControlWaiting.load(std::memory_order_acquire); }
    /** Granularidade de espera do host, calibrada uma vez por `start()` (mesma sonda `sleep_for(1ms)`
     * que já mede isto pra pacing de `realTimeRate`) -- só telemetria/teste determinístico. Usada
     * internamente pra derivar a folga permitida acima da posição de `AdvanceLimitFn` (ver seu
     * doc-comment): hosts com granularidade pequena ficam com folga pequena, hosts mais ruidosos
     * recebem mais margem, sempre dentro de `[kMinAdvanceLeadNs, kMaxAdvanceLeadNs]`. Fica em `1`
     * (nanosegundo) até a primeira calibração completar. */
    uint64_t pacingQuantumNs() const { return m_pacingQuantumNs.load(std::memory_order_relaxed); }
    /** Instante virtual em que a simulação deveria estar agora pelo pacing de tempo real (âncora de
     * parede da worker + `realTimeRate()`), mesmo que ainda não tenha chegado lá: a diferença para
     * `nowNs()` é o atraso em relação ao tempo real (no máximo kLockstepMaxPacingLagNs, o que o
     * lockstep ainda recupera). `std::nullopt` sem pacing (ilimitado), pausado ou
     * antes da primeira calibração. Base do lockstep em tempo real (ver
     * McuComponent::publishLockstepTime). Thread-safe. */
    std::optional<uint64_t> realTimeScheduleNs() const;

    /** Limite de iterações não-lineares por settle cycle. 0 = ilimitado (default). */
    void setMaxNonLinearIterations(size_t n) { m_maxNonLinearIterations.store(n, std::memory_order_relaxed); }
    size_t maxNonLinearIterations() const { return m_maxNonLinearIterations.load(std::memory_order_relaxed); }

private:
    struct EventIngressGuard {
        std::atomic<uint32_t>& pending;
        explicit EventIngressGuard(std::atomic<uint32_t>& value):pending(value) {
            auto current=pending.load(std::memory_order_relaxed);
            do {if(current==UINT32_MAX)throw std::overflow_error("Scheduler event ingress exhausted");}
            while(!pending.compare_exchange_weak(current,current+1,std::memory_order_acq_rel,std::memory_order_relaxed));
        }
        ~EventIngressGuard(){pending.fetch_sub(1,std::memory_order_release);}
        EventIngressGuard(const EventIngressGuard&)=delete;
        EventIngressGuard& operator=(const EventIngressGuard&)=delete;
    };
    void resetStateLocked();
    static constexpr uint32_t kNoComponent = std::numeric_limits<uint32_t>::max();
    void runBeforeExecution();
    /** Faixa permitida pra folga derivada de `pacingQuantumNs()` acima da posição de
     * `AdvanceLimitFn` (ver `leadNs = clamp(2*pacingQuantumNs(), kMinAdvanceLeadNs, kMaxAdvanceLeadNs)`
     * em `start()`) -- piso evita que hosts com granularidade minúscula fiquem "piscando" o teto a
     * cada ciclo; teto garante que a defasagem nunca reabre grande o bastante pra reproduzir o
     * sintoma que este recurso existe pra evitar, mesmo em hosts muito ruidosos. Ponto de partida a
     * refinar com medição ao vivo, não considerado definitivo. */
    static constexpr uint64_t kMinAdvanceLeadNs = 5'000'000;  // 5ms
    static constexpr uint64_t kMaxAdvanceLeadNs = 20'000'000; // 20ms
    /** Lockstep: maior atraso em relação ao tempo real que o pacing ainda recupera. Cobre o vaivém
     * normal de um sketch (um trecho pesado atrasa, o delay() seguinte recupera); um engasgo maior do
     * host (outro processo pesado no mesmo servidor, troca de firmware) é perdoado inteiro -- a âncora
     * volta ao instante atual -- em vez de fazer a simulação correr acelerada depois para alcançar o
     * relógio. Nunca fica presa no limite: o cronograma do QEMU precisa seguir o relógio de parede
     * (ver o achado de 2026-12-09 em Scheduler::start()). */
    static constexpr uint64_t kLockstepMaxPacingLagNs = 1'000'000'000; // 1s

    void pushEventLocked(uint64_t timeNs, uint32_t componentIndex, EventCallback callback, LockstepSync sync,
                         bool markComponentDirty=false,EventQueue::Origin origin=EventQueue::Origin::ScheduleAt);
    void publishQueueLocked() {
        if (m_queueRevision != UINT64_MAX) ++m_queueRevision;
        cancelSpeculationPoll();
        m_pendingEventSnapshot.store(m_events.size(), std::memory_order_relaxed);
        m_nextEventIsTimerSnapshot.store(m_events.nextIsTimer(),std::memory_order_relaxed);
        m_nextEventSnapshotNs.store(m_events.nextTimeNs(), std::memory_order_release);
        m_nextHardEventSnapshotNs.store(m_events.nextHardTimeNs(), std::memory_order_release);
        m_nextLoudEventSnapshotNs.store(m_events.nextLoudTimeNs(), std::memory_order_release);
    }
    void signalWorkAvailable() {
        m_workGeneration.fetch_add(1, std::memory_order_seq_cst);
        cancelSpeculationPoll();
        if (isCurrentThreadWorker()) return; // só ela espera por trabalho, e ela está aqui
        m_workGeneration.notify_all();
        // As esperas temporizadas em m_pacingWake (pacing e teto) também precisam ver trabalho
        // novo. Só notifica quando a worker está numa delas: markDirty() chama isto a cada marcação.
        if (m_workerTimedWait.load(std::memory_order_seq_cst)) {
            { std::lock_guard<std::mutex> pacingLock(m_pacingMutex); }
            m_pacingWake.notify_all();
        }
    }
    /** Antes de a worker dormir à espera do QEMU: true = há novidade dele, não durma. A resposta costuma vir em
     * dezenas de microssegundos e acordar uma thread custa outro tanto de cada lado, então a worker a procura
     * ela mesma por um instante -- enquanto isso continuar dando certo. Com a simulação esperando o tempo real
     * ou o host ocupado, ela dorme logo e só tenta de novo de vez em quando. */
    bool artifactAnsweredSoon(uint64_t observedWork, uint64_t observedAdvance);
    /** Roda o próximo evento da fila. Devolve false quando ele declarou não ter mudado nada (noteQuietEvent()). */
    bool processNextEventLocked(std::unique_lock<std::mutex>& lock);
    void rollbackSpeculationLocked(std::unique_lock<std::mutex>& lock);
    bool finishSpeculationCommitLocked(std::unique_lock<std::mutex>& lock,uint64_t token,uint64_t acceptedNs,
                                       const std::function<bool()>& commit);
    bool admitSpeculationAccessLocked(std::unique_lock<std::mutex>& lock,bool blocking);
    void refreshSpeculationChangesLocked();
    uint32_t speculationInputKindsLocked() const;
    uint32_t executionInputKindsLocked() const;
    void cancelSpeculationPoll() noexcept {
        if (!m_speculationPollArmed.load(std::memory_order_acquire)) return;
        cancelPublishedSpeculationPoll();
    }
    void cancelPublishedSpeculationPoll() noexcept;
    struct SpeculationInterrupt;
    static void invokeSpeculationInterrupt(const std::shared_ptr<SpeculationInterrupt>& interrupt);
    void interruptSpeculation();
    void setNowLocked(uint64_t timeNs) {
        m_nowNs = timeNs;
        m_nowSnapshotNs.store(timeNs, std::memory_order_release);
    }
    bool settleUntilStableLocked(std::unique_lock<std::mutex>& lock);
    void reconcileAcceptedInputsLocked(std::unique_lock<std::mutex>& lock);
    /** Incorpora marcações feitas pelo caminho não bloqueante de markDirty(). Requer m_mutex. */
    bool mergePendingDirtyLocked();

    SparseSet<uint32_t> m_dirty;
    /** Produtores que encontram m_mutex ocupado publicam aqui para nunca bloquear o consumo da
     * arena QEMU atrás de uma iteração cara do solver. Só o Scheduler move itens daqui para
     * m_dirty; duplicatas continuam colapsadas pela mesma semântica de SparseSet. */
    SparseSet<uint32_t> m_pendingDirty;
    mutable std::mutex m_pendingDirtyMutex;
    /** Há marcações em m_pendingDirty: sem nenhuma, incorporá-las não custa um mutex por evento. */
    std::atomic<bool> m_hasPendingDirty{false};
    EventQueue m_events;
    InputDomain m_inputDomain;
    std::atomic<uint32_t> m_pendingEventIngress{0};
    std::function<void()> m_speculationRollback;
    uint64_t m_speculationToken = 0;
    uint64_t m_speculationSerial = 0;
    uint64_t m_queueRevision = 0;
    uint64_t m_speculationQueueRevision = 0;
    uint64_t m_speculationWorkGeneration = 0;
    uint64_t m_speculationAdvanceGeneration = 0;
    uint64_t m_speculationResetGeneration = 0;
    uint64_t m_speculationInputRevision = 0;
    uint32_t m_speculationInputKinds = 0;
    bool m_speculationInputRequested = false,m_speculationInputClosed = false;
    bool m_speculationDeferredCommit = false;
    uint64_t m_speculationDeferredNs = 0;
    std::function<bool()> m_speculationDeferredAction;
    bool m_runUntilActive = false;
    uint64_t m_runUntilTargetNs = 0;
    std::shared_ptr<std::atomic<AcceptedAccessView::State>> m_borrowedAccessBlocked=
        std::make_shared<std::atomic<AcceptedAccessView::State>>(AcceptedAccessView::Accepted);
    std::shared_ptr<std::atomic<bool>> m_speculationAccessPermit;
    std::function<void(uint64_t)> m_prepareSpeculationInputs;
    uint64_t m_speculationOpenedNs = 0;
    uint64_t m_speculationDeadlineNs = UINT64_MAX;
    uint32_t m_speculationChanges = 0;
    std::shared_ptr<SpeculationInterrupt> m_speculationInterrupt;
    std::atomic<bool> m_speculationInterruptArmed{false};
    std::atomic<std::shared_ptr<std::atomic<bool>>> m_speculationPollState{};
    std::atomic<bool> m_speculationPollArmed{false};
    bool m_speculationPollIssued = false;
    std::thread::id m_speculationOwner;
    std::thread::id m_settledCallbackOwner;
    bool m_speculationDraining = false;
    bool m_speculationAccessReserved = false;
    bool m_speculationAccessFailed = false;
    std::condition_variable m_speculationAccessWake;
    uint64_t m_nowNs = 0;
    std::atomic<uint64_t> m_nowSnapshotNs{0};
    std::atomic<uint64_t> m_resetGeneration{0};
    std::mutex m_ownerTaskMutex;
    std::deque<std::function<void()>> m_ownerTasks;
    std::atomic<bool> m_ownerTaskPending{false};
    SettleStepFn m_settleStep;
    TimeStepBeginFn m_beginTimeStep;
    TimeStepCommitFn m_commitTimeStep;
    StableStepFn m_stableStep;
    StableStepFn m_acceptedInputs;
    std::function<void()> m_rest;
    CommandDrainFn m_commandDrain;
    CommandPendingFn m_commandPending;
    AdvanceLimitFn m_advanceLimit;
    ExactAdvanceLimitFn m_exactAdvanceLimit;
    ExactAdvanceLimitFn m_consumerAdvanceLimit;
    uint64_t refreshConsumerAdvanceLimit();
    std::atomic<uint64_t> m_consumerAdvanceSnapshotNs{UINT64_MAX};
    TimeSettledFn m_timeSettled;
    ArtifactPort m_artifact;
    // artifactAnsweredSoon(): só a worker mexe.
    int m_spinTrust = kSpinTrust / 2;
    uint32_t m_spinSkipped = 0;
    static constexpr int kSpinTrust = 16;
    BeforeExecutionFn m_beforeExecution;
    std::atomic<bool> m_beforeExecutionPending{false};
    BeforeEventFn m_beforeEvent;
    BeforeEventFailureFn m_beforeEventFailure;

    std::thread m_thread;
    std::atomic<std::thread::id> m_workerThreadId{};
    mutable std::mutex m_mutex;
    /** Geração monotônica do trabalho publicado. Ao contrário de condition_variable, atomic::wait
     * não perde um sinal que chegue antes de a worker efetivamente bloquear. */
    std::atomic<uint64_t> m_workGeneration{0};
    std::atomic<uint64_t> m_artifactNewsGeneration{0}; // ver notifyArtifactNews()
    std::atomic<uint64_t> m_artifactIngressGeneration{0};
    std::mutex m_pacingMutex;
    std::condition_variable m_pacingWake;
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_ownerParked{false};
    std::atomic<bool> m_failNextStartForTesting{false};
    std::atomic<uint64_t> m_advanceLimitWaitTimeoutNs{5'000'000};
    std::atomic<bool> m_paused{false};
    /** Setada por `stop()` ANTES de `m_thread.join()`, checada dentro de `settleUntilStableLocked()`
     * -- sem isso, um circuito que nunca converge/estabiliza (oscilação sustentada entre dois
     * estados, ex.: realimentação positiva sem atraso de propagação suficiente) prende a thread do
     * Scheduler para sempre dentro do `while (!m_dirty.empty())` daquela função: `m_running` só é
     * checado no topo do laço externo de `start()` (nunca visitado de novo enquanto preso ali dentro),
     * então `stop()` bloqueia pra sempre em `join()` -- o botão "Parar" da UI nunca responde, e (como
     * `settleUntilStableLocked` roda com `m_mutex` travado) nenhuma outra requisição IPC que precise
     * do mutex (ex.: `getSimulationTime`) responde também, travando o pipe inteiro (bug relatado
     * 2026-07-17: "Run" preso em progresso baixo + "Parar" sem resposta). True só enquanto uma
     * chamada a `stop()` está ativamente esperando a worker thread terminar (`start()` zera ao
     * começar, `stop()` rearma pra `false` depois que `join()` retorna) -- chamadores síncronos de
     * `runUntil()`/`step()` fora desse instante (ex.: `setPauseCondition` resolvendo topologia via
     * `step(0)` enquanto a simulação está parada) nunca veem esta flag true, então o comportamento
     * deles não muda. */
    std::atomic<bool> m_stopRequested{false};
    std::atomic<uint64_t> m_targetStepUs{0};
    std::atomic<double> m_realTimeRate{0.0};
    std::function<bool()> m_flowControl;
    std::atomic<bool> m_flowControlWaiting{false};
    std::atomic<uint64_t> m_pacingQuantumNs{1};
    /** Cópia da âncora de pacing da worker para realTimeScheduleNs(); `rate` 0 = sem pacing. */
    struct PacingAnchor {
        std::chrono::steady_clock::time_point wall{};
        uint64_t simNs = 0;
        double rate = 0.0;
    };
    mutable std::mutex m_pacingAnchorMutex;
    PacingAnchor m_pacingAnchor;
    /** Ver doc-comment de notifyAdvanceLimitChanged() acima. */
    std::atomic<uint64_t> m_advanceLimitGeneration{0};
    std::mutex m_advanceLimitMutationMutex;
    /** Instrumentação temporária (investigação de desempenho I2C) -- quantas vezes o ramo
     * "advanceLimited" esperou, e quanto tempo real cada wait_for() realmente levou (soma). Antes
     * da correção de notifyAdvanceLimitChanged(), cada ocorrência pagava ~5ms cheios; depois, só
     * paga o tempo real até o próximo avanço genuíno. */
    std::atomic<uint64_t> m_advanceLimitWaitCount{0};
    std::atomic<uint64_t> m_advanceLimitWaitNanoseconds{0};
    std::atomic<uint64_t> m_pacingSleepNanoseconds{0};
    std::atomic<uint64_t> m_lockstepIdleWaitNanoseconds{0};
    std::atomic<size_t> m_maxNonLinearIterations{0};
    std::atomic<uint64_t> m_maximumTimeStepNs{0};
    std::atomic<bool> m_profilingEnabled{false};
    std::atomic<uint64_t> m_eventsProcessed{0};
    std::atomic<uint64_t> m_timeSteps{0};
    std::atomic<uint64_t> m_settleIterations{0};
    std::atomic<uint64_t> m_settleNanoseconds{0};
    std::atomic<uint64_t> m_maxSettleNanoseconds{0};
    std::atomic<uint64_t> m_maxSettleAtNowNs{0};
    std::atomic<uint64_t> m_pendingEventSnapshot{0};
    /** Instante do evento mais cedo na fila (UINT64_MAX se vazia), escrito sob m_mutex e lido sem
     * ele pela espera de pacing: um evento agendado por outra thread para um instante que a worker
     * já alcançou precisa encerrar a espera. */
    std::atomic<uint64_t> m_nextEventSnapshotNs{std::numeric_limits<uint64_t>::max()};
    std::atomic<bool> m_nextEventIsTimerSnapshot{false};
    /** O mesmo para os eventos LockstepSync::Hard. */
    std::atomic<uint64_t> m_nextHardEventSnapshotNs{std::numeric_limits<uint64_t>::max()};
    /** E para todos menos os LockstepSync::Quiet. */
    std::atomic<uint64_t> m_nextLoudEventSnapshotNs{std::numeric_limits<uint64_t>::max()};
    /** true enquanto a worker está numa espera temporizada em m_pacingWake (ver signalWorkAvailable). */
    std::atomic<bool> m_workerTimedWait{false};
    /** Threads bloqueadas em synchronized() esperando m_mutex (ver synchronized()). */
    mutable std::atomic<uint32_t> m_externalLockWaiters{0};
    uint64_t m_currentTimeStepNs = 0;
    // Só a thread que roda o laço mexe nos dois.
    bool m_quietEvent = false;
    bool m_stepDisturbed = false; // algum evento deste passo mudou o circuito ou os sinais
    uint64_t m_minimumTimeStepNs = 1;
    bool m_adaptiveTimeStep = false;
    bool m_lastSettleConverged = true;
};

} // namespace lasecsimul::simulation
