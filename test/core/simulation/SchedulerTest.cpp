#include "simulation/Scheduler.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <thread>
#include <vector>
// assert() é a verificação deste teste. Em Release o CMake define NDEBUG e cada assert() viraria
// no-op: o baseline noturno (Release) aprovava o teste sem checar nada. <assert.h> redefine
// assert() conforme NDEBUG a cada inclusão; por isso vem depois dos outros includes.
#undef NDEBUG
#include <assert.h>

using lasecsimul::simulation::LockstepSync;
using lasecsimul::simulation::Scheduler;

namespace {

void testOrderedEvents() {
    std::vector<int> ran;
    Scheduler* schedulerPtr = nullptr;
    Scheduler scheduler(8, [&schedulerPtr] {
        schedulerPtr->dirtySet().clear();
        return false;
    });
    schedulerPtr = &scheduler;

    scheduler.scheduleAt(30, [&ran] { ran.push_back(3); });
    scheduler.scheduleAt(10, [&ran] { ran.push_back(1); });
    scheduler.scheduleAt(20, [&ran] { ran.push_back(2); });

    scheduler.runUntil(30);

    assert((ran == std::vector<int>{1, 2, 3}));
    assert(scheduler.nowNs() == 30);
}

// Um temporizador rearmado fica uma vez só na fila, no prazo novo; a ordem no mesmo instante é a de quem armou
// por último; desarmado, não roda.
void testTimersMoveInPlace() {
    std::vector<int> ran;
    Scheduler scheduler(8, [] { return false; });
    const auto a = Scheduler::makeTimer([&] { ran.push_back(1); });
    const auto b = Scheduler::makeTimer([&] { ran.push_back(2); });
    const auto c = Scheduler::makeTimer([&] { ran.push_back(3); });
    scheduler.setTimer(a, 10, LockstepSync::Soft, 1);
    scheduler.setTimer(b, 20, LockstepSync::Soft, 1);
    scheduler.setTimer(c, 15, LockstepSync::Soft, 1);
    scheduler.scheduleAt(20, [&] { ran.push_back(4); });
    scheduler.setTimer(a, 20, LockstepSync::Soft, 2); // depois de b e do evento avulso
    scheduler.setTimer(c, Scheduler::kTimerOff, LockstepSync::Soft, 2);
    assert(scheduler.pendingEventCount() == 3);
    scheduler.runUntil(30);
    assert((ran == std::vector<int>{2, 4, 1}));
    assert(scheduler.pendingEventCount() == 0);

    // Uma decisão mais velha que chega atrasada não desfaz a mais nova.
    scheduler.setTimer(a, 40, LockstepSync::Soft, 5);
    scheduler.setTimer(a, 60, LockstepSync::Soft, 4);
    scheduler.runUntil(45);
    assert((ran == std::vector<int>{2, 4, 1, 1}));

    // O dono pode sumir com o temporizador armado; reset() o desarma e ele volta a poder ser armado.
    auto gone = Scheduler::makeTimer([&] { ran.push_back(9); });
    scheduler.setTimer(gone, 50, LockstepSync::Soft, 1);
    gone.reset();
    scheduler.runUntil(50);
    assert(ran.back() == 9);
    scheduler.setTimer(b, 70, LockstepSync::Soft, 2);
    scheduler.reset();
    assert(scheduler.pendingEventCount() == 0);
    scheduler.setTimer(b, 5, LockstepSync::Soft, 3);
    scheduler.runUntil(5);
    assert(ran.back() == 2);
}

// Muitos temporizadores trocando de prazo ao acaso saem na mesma ordem de uma lista ordenada.
void testTimerOrderMatchesReference() {
    struct Entry { uint64_t atNs = 0; uint64_t order = 0; bool armed = false; };
    constexpr int kTimers = 40;
    std::vector<Entry> reference(kTimers);
    std::vector<std::pair<uint64_t, int>> ran;
    Scheduler scheduler(8, [] { return false; });
    std::vector<std::shared_ptr<Scheduler::Timer>> timers;
    for (int i = 0; i < kTimers; ++i) {
        timers.push_back(Scheduler::makeTimer([&, i] {
            ran.emplace_back(scheduler.nowNs(), i);
            scheduler.noteQuietEvent();
        }));
    }
    uint64_t random = 88172645463325252ull, order = 0;
    const auto next = [&] { random ^= random << 13; random ^= random >> 7; random ^= random << 17; return random; };
    for (uint64_t round = 1; round <= 400; ++round) {
        const uint64_t nowNs = scheduler.nowNs();
        for (int k = 0; k < 12; ++k) {
            const int i = static_cast<int>(next() % kTimers);
            const bool off = next() % 5 == 0;
            const uint64_t atNs = nowNs + 1 + next() % 50;
            const LockstepSync sync = next() % 3 == 0 ? LockstepSync::Hard : LockstepSync::Soft;
            scheduler.setTimer(timers[i], off ? Scheduler::kTimerOff : atNs, sync, ++order);
            reference[i] = {atNs, order, !off};
        }
        ran.clear();
        const uint64_t untilNs = nowNs + next() % 40;
        scheduler.runUntil(untilNs);
        std::vector<std::pair<uint64_t, int>> expected;
        for (int i = 0; i < kTimers; ++i)
            if (reference[i].armed && reference[i].atNs <= untilNs) expected.emplace_back(reference[i].atNs, i);
        std::sort(expected.begin(), expected.end(), [&](const auto& a, const auto& b) {
            return a.first != b.first ? a.first < b.first : reference[a.second].order < reference[b.second].order;
        });
        assert(ran == expected);
        for (const auto& [atNs, i] : expected) reference[i].armed = false;
    }
}

// Um despertar que não muda nada anda o relógio sem cortar o passo de tempo; o que muda fecha o passo no
// instante dele, e os silenciosos de antes ficam dentro desse passo.
void testQuietTimersDoNotCutTheTimeStep() {
    std::vector<std::pair<uint64_t, uint64_t>> steps;
    std::vector<uint64_t> stable;
    Scheduler* self = nullptr;
    Scheduler scheduler(8, [&] { self->dirtySet().clear(); return false; });
    self = &scheduler;
    scheduler.setMaximumTimeStepNs(100);
    scheduler.setTimeStepCallbacks([](uint64_t, uint64_t) {},
                                   [&](uint64_t from, uint64_t to, bool) {
                                       steps.emplace_back(from, to);
                                       return Scheduler::TimeStepDecision{};
                                   });
    scheduler.setStableStepCallback([&](uint64_t nowNs) { stable.push_back(nowNs); });
    std::vector<uint64_t> quietAt;
    std::shared_ptr<Scheduler::Timer> quiet;
    uint64_t version = 0;
    quiet = Scheduler::makeTimer([&] {
        quietAt.push_back(scheduler.nowNs());
        scheduler.noteQuietEvent();
        scheduler.setTimer(quiet, scheduler.nowNs() + 7, LockstepSync::Soft, ++version);
    });
    scheduler.setTimer(quiet, 7, LockstepSync::Soft, ++version);
    const auto loud = Scheduler::makeTimer([&] { scheduler.markDirty(1); });
    scheduler.setTimer(loud, 130, LockstepSync::Soft, 1);
    scheduler.scheduleAt(150, [] {}); // um evento avulso fecha o passo, como sempre
    scheduler.runUntil(200);

    assert(quietAt.size() == 28 && quietAt.front() == 7 && quietAt.back() == 196);
    assert((steps == std::vector<std::pair<uint64_t, uint64_t>>{{0, 100}, {100, 130}, {130, 150}, {150, 200}}));
    assert((stable == std::vector<uint64_t>{100, 130, 150, 200}));
    assert(scheduler.nowNs() == 200);
}

// O passo recusado não volta para antes de um despertar que já rodou: o relógio dos módulos nunca recua.
void testRejectedStepKeepsTimersInThePast() {
    std::vector<std::pair<uint64_t, uint64_t>> accepted;
    Scheduler scheduler(8, [] { return false; });
    scheduler.setMaximumTimeStepNs(1000);
    scheduler.configureAdaptiveTimeStep(1000, 1, true);
    bool refuse = true;
    scheduler.setTimeStepCallbacks([](uint64_t, uint64_t) {},
                                   [&](uint64_t from, uint64_t to, bool boundary) {
                                       if (refuse && !boundary && to - from > 500) return Scheduler::TimeStepDecision{false, 4.0};
                                       accepted.emplace_back(from, to);
                                       refuse = false;
                                       return Scheduler::TimeStepDecision{true, 0.5};
                                   });
    uint64_t lowest = UINT64_MAX, ranAt = 0;
    const auto quiet = Scheduler::makeTimer([&] { ranAt = scheduler.nowNs(); scheduler.noteQuietEvent(); });
    const auto later = Scheduler::makeTimer([&] { lowest = std::min(lowest, scheduler.nowNs()); scheduler.noteQuietEvent(); });
    scheduler.setTimer(quiet, 900, LockstepSync::Soft, 1);
    scheduler.setTimer(later, 950, LockstepSync::Soft, 1);
    scheduler.runUntil(1000);
    assert(ranAt == 900 && lowest == 950);
    assert(accepted.front().first == 0 && accepted.front().second >= 950);
    assert(accepted.back().second == 1000);
}

void testSameTimestampIsDeterministic() {
    std::vector<int> ran;
    Scheduler* schedulerPtr = nullptr;
    Scheduler scheduler(8, [&schedulerPtr] {
        schedulerPtr->dirtySet().clear();
        return false;
    });
    schedulerPtr = &scheduler;

    scheduler.scheduleAt(10, [&ran] { ran.push_back(1); });
    scheduler.scheduleAt(10, [&ran] { ran.push_back(2); });
    scheduler.scheduleAt(10, [&ran] { ran.push_back(3); });

    scheduler.runUntil(10);

    assert((ran == std::vector<int>{1, 2, 3}));
}

void testDirtyDuplicateOnce() {
    std::vector<uint32_t> drained;
    Scheduler* schedulerPtr = nullptr;
    Scheduler scheduler(2, [&schedulerPtr, &drained] {
        drained.assign(schedulerPtr->dirtySet().dense().begin(), schedulerPtr->dirtySet().dense().end());
        schedulerPtr->dirtySet().clear();
        return false;
    });
    schedulerPtr = &scheduler;

    scheduler.markDirty(1);
    scheduler.markDirty(1);
    scheduler.runUntil(0);

    assert((drained == std::vector<uint32_t>{1}));
    assert(scheduler.dirtyCount() == 0);
}

void testResetClearsEventsAndDirty() {
    bool ran = false;
    Scheduler* schedulerPtr = nullptr;
    Scheduler scheduler(2, [&schedulerPtr] {
        schedulerPtr->dirtySet().clear();
        return false;
    });
    schedulerPtr = &scheduler;

    scheduler.markDirty(1);
    scheduler.scheduleAt(10, [&ran] { ran = true; });
    scheduler.reset();
    scheduler.runUntil(10);

    assert(!ran);
    assert(scheduler.nowNs() == 10);
    assert(scheduler.dirtyCount() == 0);
    assert(scheduler.pendingEventCount() == 0);
}

void testStopDoesNotBlock() {
    Scheduler* schedulerPtr = nullptr;
    Scheduler scheduler(2, [&schedulerPtr] {
        schedulerPtr->dirtySet().clear();
        return false;
    });
    schedulerPtr = &scheduler;

    scheduler.start();
    const auto start = std::chrono::steady_clock::now();
    scheduler.stop();
    const auto elapsed = std::chrono::steady_clock::now() - start;

    assert(elapsed < std::chrono::seconds(1));
}

void testAsyncModeAdvancesWithoutScheduledEvents() {
    Scheduler* schedulerPtr = nullptr;
    std::atomic<uint64_t> stableSteps{0};
    Scheduler scheduler(2, [&schedulerPtr] {
        schedulerPtr->dirtySet().clear();
        return false;
    });
    schedulerPtr = &scheduler;
    scheduler.setMaximumTimeStepNs(100);
    scheduler.setStableStepCallback([&](uint64_t) { ++stableSteps; });
    scheduler.start();

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (scheduler.nowNs() == 0 && std::chrono::steady_clock::now() < deadline)
        std::this_thread::yield();
    scheduler.stop();

    assert(scheduler.nowNs() > 0);
    assert(stableSteps.load() > 0);
}

void testRealTimeRateCapsVirtualAdvanceWithoutFixedDelay() {
    Scheduler* schedulerPtr = nullptr;
    Scheduler scheduler(2, [&schedulerPtr] {
        schedulerPtr->dirtySet().clear();
        return false;
    });
    schedulerPtr = &scheduler;
    scheduler.setMaximumTimeStepNs(1'000'000); // granularidade do fixture, não parâmetro do produto
    scheduler.setRealTimeRate(1.0);

    scheduler.start();
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    scheduler.stop();

    // A margem absorve a granularidade do host. Uma regressão para ilimitado avança ordens de
    // grandeza além deste limite; não se exige uma duração absoluta exata da máquina de CI.
    assert(scheduler.nowNs() > 0);
    assert(scheduler.nowNs() <= 100'000'000);
}

// Achado 2026-07-23 -- ver .claude/plans/humble-waddling-parnas.md: AdvanceLimitFn permite que
// alguém de fora (SimulationSession, seguindo o MCU mais lento da sessão) trave m_nowNs() na
// posição confirmada desse MCU mais uma folga, sem o Scheduler saber o que é um MCU. Substituiu um
// design anterior (PacingRateLimitFn, um multiplicador de taxa alimentado por uma razão suavizada
// por EMA) que falhou em teste ao vivo duas vezes -- ver doc-comment do tipo em Scheduler.hpp.
// Estes testes cobrem só o MECANISMO do teto em isolamento (nenhum MCU/QEMU envolvido) -- ver
// McuSchedulerPacingSyncTest.cpp pro comportamento fim-a-fim com um MCU sintético de verdade.
void testAdvanceLimitCapsElectricalAdvance() {
    Scheduler* schedulerPtr = nullptr;
    Scheduler scheduler(2, [&schedulerPtr] {
        schedulerPtr->dirtySet().clear();
        return false;
    });
    schedulerPtr = &scheduler;
    scheduler.setMaximumTimeStepNs(100'000);
    scheduler.setRealTimeRate(1.0);
    constexpr uint64_t kReferencePositionNs = 5'000'000; // 5ms
    scheduler.setAdvanceLimitCallback([kReferencePositionNs] {
        return std::optional<uint64_t>(kReferencePositionNs);
    });

    scheduler.start();
    std::this_thread::sleep_for(std::chrono::milliseconds(80)); // bem mais que o suficiente pra calibrar e travar no teto
    scheduler.stop();

    // leadNs = clamp(2*pacingQuantumNs(), 5ms, 20ms) -- ver doc-comment de AdvanceLimitFn.
    const uint64_t leadNs = std::clamp<uint64_t>(2 * scheduler.pacingQuantumNs(), 5'000'000ULL, 20'000'000ULL);
    assert(scheduler.nowNs() > 0);
    assert(scheduler.nowNs() <= kReferencePositionNs + leadNs);
}

void testAdvanceLimitLiftsImmediatelyWhenReferenceMoves() {
    Scheduler* schedulerPtr = nullptr;
    Scheduler scheduler(2, [&schedulerPtr] {
        schedulerPtr->dirtySet().clear();
        return false;
    });
    schedulerPtr = &scheduler;
    scheduler.setMaximumTimeStepNs(100'000);
    scheduler.setRealTimeRate(1.0);
    std::atomic<uint64_t> referencePositionNs{1'000'000}; // 1ms -- teto bem apertado no inicio
    scheduler.setAdvanceLimitCallback([&referencePositionNs] {
        return std::optional<uint64_t>(referencePositionNs.load(std::memory_order_relaxed));
    });

    scheduler.start();
    std::this_thread::sleep_for(std::chrono::milliseconds(40)); // deixa travar no teto apertado
    const uint64_t cappedNowNs = scheduler.nowNs();
    assert(cappedNowNs < 30'000'000); // bem abaixo do que 40ms sem freio alcancaria

    referencePositionNs.store(500'000'000, std::memory_order_relaxed); // sobe MUITO o teto
    scheduler.notifyAdvanceLimitChanged();
    std::this_thread::sleep_for(std::chrono::milliseconds(40)); // agora deveria progredir livremente
    scheduler.stop();

    // Retomou de verdade (sem decaimento gradual nenhum pra esperar) -- nao ficou preso perto do
    // teto antigo.
    assert(scheduler.nowNs() > cappedNowNs + 20'000'000);
}

// Lockstep exato (QEMU -icount): o teto não tem folga nenhuma, e o Core avança até ele mesmo sem
// evento na fila -- o guest pode estar parado esperando o Core chegar ao instante que publicou.
void testExactAdvanceLimitHasNoLeadAndAdvancesWithoutEvents() {
    Scheduler* schedulerPtr = nullptr;
    Scheduler scheduler(2, [&schedulerPtr] {
        schedulerPtr->dirtySet().clear();
        return false;
    });
    schedulerPtr = &scheduler;
    scheduler.setMaximumTimeStepNs(0);
    scheduler.setRealTimeRate(0.0);
    std::atomic<uint64_t> limitNs{3'000'000};
    scheduler.setExactAdvanceLimitCallback([&limitNs] {
        return std::optional<uint64_t>(limitNs.load(std::memory_order_relaxed));
    });
    std::atomic<uint64_t> settledNs{0};
    scheduler.setTimeSettledCallback([&settledNs](uint64_t nowNs, uint64_t, uint64_t) {
        settledNs.store(nowNs, std::memory_order_relaxed);
    });

    scheduler.start();
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    assert(scheduler.nowNs() == 3'000'000);
    assert(settledNs.load() == 3'000'000);

    limitNs.store(7'000'000, std::memory_order_relaxed);
    scheduler.notifyAdvanceLimitChanged();
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    scheduler.stop();
    assert(scheduler.nowNs() == 7'000'000);
    assert(settledNs.load() == 7'000'000);
}

// Evento suave (o padrão: todo evento do circuito) não limita o horizonte rígido do lockstep, mas
// continua sendo o próximo evento -- e um rígido (do MCU) sai da contagem quando processado.
// Achado 2026-12-12 (ESP32 ligado com a simulacao ja' rodando): um evento marcado para o instante em que o
// Core esta', com o teto exatamente ali, nunca rodava. O Core publicava ao QEMU 1 ns antes dele e os dois
// esperavam um pelo outro para sempre. Um evento que o guest ainda nao alcancou continua esperando por ele.
void testDueEventRunsWithoutRoomToAdvance() {
    Scheduler* schedulerPtr = nullptr;
    Scheduler scheduler(2, [&schedulerPtr] {
        schedulerPtr->dirtySet().clear();
        return false;
    });
    schedulerPtr = &scheduler;
    scheduler.setRealTimeRate(0.0);
    std::atomic<uint64_t> limitNs{5'000};
    scheduler.setExactAdvanceLimitCallback([&limitNs] { return std::optional<uint64_t>(limitNs.load()); });
    const auto waitUntil = [](const auto& done) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!done() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return done();
    };
    scheduler.start();
    assert(waitUntil([&] { return scheduler.nowNs() == 5'000; }));

    std::atomic<int> ran{0};
    scheduler.scheduleAt(5'000, [&ran] { ++ran; });
    assert(waitUntil([&] { return ran.load() == 1; }));
    assert(scheduler.nowNs() == 5'000);

    // Core adiantado: o guest esta' em 2 us e o evento e' de 4 us.
    limitNs.store(2'000);
    scheduler.scheduleAt(4'000, [&ran] { ++ran; });
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    assert(ran.load() == 1);
    limitNs.store(4'000);
    scheduler.notifyAdvanceLimitChanged();
    assert(waitUntil([&] { return ran.load() == 2; }));
    assert(scheduler.nowNs() == 5'000); // o relogio nao volta
    scheduler.stop();
}

void testSoftEventsStayOutOfTheHardHorizon() {
    Scheduler* schedulerPtr = nullptr;
    Scheduler scheduler(2, [&schedulerPtr] {
        schedulerPtr->dirtySet().clear();
        return false;
    });
    schedulerPtr = &scheduler;
    scheduler.setMaximumTimeStepNs(0);
    scheduler.setRealTimeRate(0.0);
    std::atomic<uint64_t> limitNs{500'000};
    scheduler.setExactAdvanceLimitCallback([&limitNs] {
        return std::optional<uint64_t>(limitNs.load(std::memory_order_relaxed));
    });
    std::atomic<uint64_t> nextNs{0}, nextHardNs{0};
    scheduler.setTimeSettledCallback([&](uint64_t, uint64_t next, uint64_t nextHard) {
        nextNs.store(next, std::memory_order_relaxed);
        nextHardNs.store(nextHard, std::memory_order_relaxed);
    });
    std::atomic<int> fired{0};
    scheduler.scheduleAt(1'000'000, [&fired] { fired.fetch_add(1); });
    scheduler.scheduleAt(2'000'000, [&fired] { fired.fetch_add(1); }, LockstepSync::Hard);

    scheduler.start();
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    assert(scheduler.nowNs() == 500'000);
    assert(nextNs.load() == 1'000'000);
    assert(nextHardNs.load() == 2'000'000);

    limitNs.store(1'500'000, std::memory_order_relaxed);
    scheduler.notifyAdvanceLimitChanged();
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    assert(fired.load() == 1);
    assert(nextNs.load() == 2'000'000);
    assert(nextHardNs.load() == 2'000'000);

    limitNs.store(3'000'000, std::memory_order_relaxed);
    scheduler.notifyAdvanceLimitChanged();
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    scheduler.stop();
    assert(fired.load() == 2);
    assert(nextNs.load() == std::numeric_limits<uint64_t>::max());
    assert(nextHardNs.load() == std::numeric_limits<uint64_t>::max());
}

// Contrato da regra geral (2026-12-09, ver LockstepSync): qualquer evento agendado sem dizer nada --
// por qualquer porta de entrada do Scheduler, inclusive de dentro do settle e reagendado pelo próprio
// callback, que é como todo componente periódico funciona -- é suave. Um componente novo herda isto
// sem fazer nada; só um evento Hard explícito limita o horizonte rígido do ESP32.
void testEventsAreSoftUnlessDeclaredHard() {
    Scheduler* schedulerPtr = nullptr;
    std::atomic<bool> scheduleFromSettle{true};
    Scheduler scheduler(4, [&schedulerPtr, &scheduleFromSettle] {
        schedulerPtr->dirtySet().clear();
        // Porta usada por componentes dentro de stamp() (WaveGen, Clock, PLC/Python/sinal, HART).
        if (scheduleFromSettle.exchange(false)) schedulerPtr->scheduleEventUnlocked(4'000'000, [] {});
        return false;
    });
    schedulerPtr = &scheduler;
    scheduler.setMaximumTimeStepNs(0);
    scheduler.setRealTimeRate(0.0);
    std::atomic<uint64_t> limitNs{100'000};
    scheduler.setExactAdvanceLimitCallback([&limitNs] {
        return std::optional<uint64_t>(limitNs.load(std::memory_order_relaxed));
    });
    std::atomic<uint64_t> nextNs{0}, nextHardNs{0};
    scheduler.setTimeSettledCallback([&](uint64_t, uint64_t next, uint64_t nextHard) {
        nextNs.store(next, std::memory_order_relaxed);
        nextHardNs.store(nextHard, std::memory_order_relaxed);
    });
    // Fonte periódica genérica: reagenda a si mesma a cada 200 us, como qualquer componente periódico.
    std::atomic<int> ticks{0};
    std::function<void()> tick = [&] {
        ticks.fetch_add(1);
        scheduler.scheduleEvent(200'000, tick);
    };
    scheduler.scheduleEvent(200'000, tick);
    scheduler.scheduleAt(1'000'000, [] {});
    scheduler.scheduleEvent(1'500'000, 2u);
    scheduler.scheduleAt(2'500'000, 3u);
    scheduler.markDirty(0);

    scheduler.start();
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    assert(scheduler.nowNs() == 100'000);
    assert(nextNs.load() == 200'000);
    assert(nextHardNs.load() == std::numeric_limits<uint64_t>::max());

    // Andando, a fonte periódica dispara e se reagenda; nada disso entra no horizonte rígido.
    limitNs.store(3'000'000, std::memory_order_relaxed);
    scheduler.notifyAdvanceLimitChanged();
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    assert(scheduler.nowNs() == 3'000'000);
    assert(ticks.load() == 15);
    assert(nextNs.load() == 3'200'000);
    assert(nextHardNs.load() == std::numeric_limits<uint64_t>::max());

    // Só um Hard declarado limita o horizonte rígido.
    scheduler.scheduleAt(3'600'000, [] {}, LockstepSync::Hard);
    limitNs.store(3'100'000, std::memory_order_relaxed);
    scheduler.notifyAdvanceLimitChanged();
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    scheduler.stop();
    assert(nextNs.load() == 3'200'000);
    assert(nextHardNs.load() == 3'600'000);
}

// Lockstep em tempo real: o QEMU acompanha a posição que o pacing quer agora, não a que o Core
// alcançou. Sem pacing ela não existe; parado no teto do guest ela segue o relógio de parede, até o
// atraso máximo recuperável -- e um atraso maior é perdoado (âncora no instante atual) em vez de
// virar corrida depois.
void testRealTimeScheduleFollowsTheWallClockWithBoundedLag() {
    Scheduler* schedulerPtr = nullptr;
    Scheduler scheduler(2, [&schedulerPtr] {
        schedulerPtr->dirtySet().clear();
        return false;
    });
    schedulerPtr = &scheduler;
    scheduler.setMaximumTimeStepNs(0);
    std::atomic<uint64_t> limitNs{1'000'000};
    scheduler.setExactAdvanceLimitCallback([&limitNs] {
        return std::optional<uint64_t>(limitNs.load(std::memory_order_relaxed));
    });

    scheduler.setRealTimeRate(0.0);
    scheduler.start();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    assert(scheduler.nowNs() == 1'000'000);
    assert(!scheduler.realTimeScheduleNs());
    scheduler.stop();
    assert(!scheduler.realTimeScheduleNs());

    scheduler.reset();
    limitNs.store(1'000'000, std::memory_order_relaxed);
    scheduler.setRealTimeRate(1.0);
    scheduler.start();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    assert(scheduler.nowNs() == 1'000'000);
    const std::optional<uint64_t> early = scheduler.realTimeScheduleNs();
    assert(early && *early >= 1'000'000 + 30'000'000 && *early <= 1'000'000 + 200'000'000);
    std::this_thread::sleep_for(std::chrono::milliseconds(1150));
    const std::optional<uint64_t> capped = scheduler.realTimeScheduleNs();
    assert(capped && *capped == 1'000'000 + 1'000'000'000);

    // Guest liberado, circuito com um evento por ms. O atraso passou do limite: é perdoado no
    // primeiro ciclo que avança e o Core segue no ritmo real dali, sem correr 1 s acelerado.
    std::function<void()> tick = [&] { scheduler.scheduleEvent(1'000'000, tick); };
    scheduler.scheduleEvent(1'000'000, tick);
    limitNs.store(5'000'000'000, std::memory_order_relaxed);
    scheduler.notifyAdvanceLimitChanged();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const uint64_t caughtUpNs = scheduler.nowNs();
    scheduler.stop();
    // ~50 ms no ritmo real; com a corrida de recuperação estaria em ~1,05 s.
    assert(caughtUpNs > 1'000'000 + 20'000'000 && caughtUpNs < 1'000'000 + 300'000'000);
}

// Achado 2026-12-09 (8-12 estações num servidor thin-client): com o guest lento o tempo todo, o
// atraso batia no limite e a âncora deslizava só o excedente a cada ciclo -- o cronograma passava a
// andar no ritmo do próprio Core (schedule == now + 1 s). O controlador de tempo real do QEMU (patch
// 0020) só estica as instruções enquanto o guest perde ritmo em relação ao cronograma (dv < ds); com
// ds == dv ele voltava a 1x e a estação ficava presa a ~0,27x do tempo real. O cronograma tem de
// continuar andando no relógio de parede mesmo depois de o atraso passar do limite.
void testRealTimeScheduleKeepsWallClockPaceWhenTheGuestStaysSlow() {
    Scheduler* schedulerPtr = nullptr;
    Scheduler scheduler(2, [&schedulerPtr] {
        schedulerPtr->dirtySet().clear();
        return false;
    });
    schedulerPtr = &scheduler;
    scheduler.setMaximumTimeStepNs(0);
    scheduler.setRealTimeRate(1.0);
    // Guest a 0,25x do tempo real, medido no relógio de parede (imune à granularidade do sleep).
    const auto wallStart = std::chrono::steady_clock::now();
    const auto guestNs = [wallStart] {
        return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                         std::chrono::steady_clock::now() - wallStart).count() / 4);
    };
    scheduler.setExactAdvanceLimitCallback([&guestNs] { return std::optional<uint64_t>(guestNs()); });
    std::function<void()> tick = [&] { scheduler.scheduleEvent(1'000'000, tick); };
    scheduler.scheduleEvent(1'000'000, tick);
    std::atomic<bool> driving{true};
    std::thread driver([&] {
        while (driving.load()) {
            scheduler.notifyAdvanceLimitChanged();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    });
    scheduler.start();
    // O atraso cresce 0,75 s por segundo e passa do limite (1 s) por volta de 1,33 s.
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    const auto w1 = std::chrono::steady_clock::now();
    const std::optional<uint64_t> s1 = scheduler.realTimeScheduleNs();
    const uint64_t n1 = scheduler.nowNs();
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    const auto w2 = std::chrono::steady_clock::now();
    const std::optional<uint64_t> s2 = scheduler.realTimeScheduleNs();
    const uint64_t n2 = scheduler.nowNs();
    driving.store(false);
    driver.join();
    scheduler.stop();
    assert(s1 && s2 && *s2 > *s1 && n2 > n1);
    const double wallNs = static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(w2 - w1).count());
    const double scheduleAdvance = static_cast<double>(*s2 - *s1) / wallNs;
    const double coreAdvance = static_cast<double>(n2 - n1) / wallNs;
    std::printf("[info] guest lento: cronograma %.2fx do relogio, Core %.2fx, atraso %.0f ms\n", scheduleAdvance,
                coreAdvance, static_cast<double>(*s2 - n2) / 1e6);
    // Preso no limite o cronograma andaria como o Core (~0,25x).
    assert(scheduleAdvance > 0.7);
    assert(coreAdvance < 0.5);
    assert(*s2 - n2 <= 1'000'000'000ull);
}

// Achado 2026-09-29: as gerações observadas pela espera eram lidas DEPOIS de runUntil(). Uma posição
// publicada entre a leitura do teto e o fim do ciclo (a thread de poll do MCU faz isso ao ver uma
// leitura de GPIO do QEMU) entrava no valor "observado" e a espera dormia os 5 ms inteiros. Aqui o
// próprio callback do teto publica a nova posição logo depois de ser amostrado.
void testAdvanceLimitChangeDuringCycleIsNotLost() {
    Scheduler* schedulerPtr = nullptr;
    Scheduler scheduler(2, [&schedulerPtr] {
        schedulerPtr->dirtySet().clear();
        return false;
    });
    schedulerPtr = &scheduler;
    scheduler.setMaximumTimeStepNs(100'000);
    scheduler.setRealTimeRate(0.0); // sem pacing: só o teto limita, isolando a espera do teto
    // Com o prazo de produção (5 ms) o wakeup perdido custava 5 ms, da ordem da latência de
    // escalonamento de uma suíte paralela: o teste falhava sob carga sem o bug. Com 30 s, perder a
    // notificação trava o avanço por 30 s; a notificação entregue libera em microssegundos.
    scheduler.setAdvanceLimitWaitTimeoutForTesting(std::chrono::seconds(30));
    std::atomic<uint64_t> referencePositionNs{1'000'000};
    std::atomic<bool> publishAfterSample{false};
    std::atomic<int64_t> publishedAtNs{0};
    const auto steadyNs = [] {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(
                   std::chrono::steady_clock::now().time_since_epoch()).count();
    };
    scheduler.setAdvanceLimitCallback([&] {
        const uint64_t sampled = referencePositionNs.load(std::memory_order_relaxed);
        if (publishAfterSample.exchange(false)) {
            referencePositionNs.store(sampled + 500'000'000, std::memory_order_relaxed);
            publishedAtNs.store(steadyNs(), std::memory_order_relaxed);
            schedulerPtr->notifyAdvanceLimitChanged();
        }
        return std::optional<uint64_t>(sampled);
    });

    scheduler.start();
    std::this_thread::sleep_for(std::chrono::milliseconds(40)); // trava no teto inicial
    const uint64_t cappedNowNs = scheduler.nowNs();
    publishAfterSample.store(true, std::memory_order_relaxed);
    // Acorda a worker sem mudar o teto: o ciclo seguinte amostra o teto antigo e o callback publica
    // o novo DURANTE esse ciclo, que é o cenário do bug.
    scheduler.notifyAdvanceLimitChanged();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (scheduler.nowNs() <= cappedNowNs && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::yield();
    }
    const int64_t passedAtNs = steadyNs();
    scheduler.stop();

    assert(publishedAtNs.load() != 0);
    assert(scheduler.nowNs() > cappedNowNs);
    const int64_t reactionNs = passedAtNs - publishedAtNs.load();
    std::printf("  [info] teto publicado no meio do ciclo: avanço retomado em %.3f ms\n", reactionNs / 1e6);
    assert(reactionNs < 5'000'000'000); // antes: o prazo inteiro da espera (30 s aqui)
}

// Achado 2026-09-29: a thread de poll do MCU agenda a leitura de GPIO no instante publicado pelo
// QEMU, mas a worker podia já ter passado desse instante e estar numa espera de pacing longa. A
// espera ignorava trabalho novo (a leitura ficava parada até o prazo, com o QEMU bloqueado), e o
// evento atrasado fazia m_nowNs voltar para o instante dele.
void testLateEventEndsPacingSleepWithoutMovingTimeBack() {
    Scheduler* schedulerPtr = nullptr;
    Scheduler scheduler(2, [&schedulerPtr] {
        schedulerPtr->dirtySet().clear();
        return false;
    });
    schedulerPtr = &scheduler;
    // Um passo de 400 ms simulados: o primeiro ciclo chega a 400 ms em poucos ms de parede e o
    // pacing dorme até o relógio de parede alcançar.
    scheduler.setMaximumTimeStepNs(400'000'000);
    scheduler.setRealTimeRate(1.0);

    const auto startedAt = std::chrono::steady_clock::now();
    scheduler.start();
    const auto reachDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (scheduler.nowNs() < 400'000'000 && std::chrono::steady_clock::now() < reachDeadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(20)); // entra na espera de pacing
    const uint64_t nowBefore = scheduler.nowNs();
    assert(nowBefore >= 400'000'000);

    std::atomic<uint64_t> nowInCallback{0};
    std::atomic<int64_t> ranAtNs{0};
    const auto scheduledAt = std::chrono::steady_clock::now();
    scheduler.scheduleAt(nowBefore - 1'000, [&] {
        nowInCallback.store(schedulerPtr->nowNs(), std::memory_order_relaxed);
        ranAtNs.store((std::chrono::steady_clock::now() - scheduledAt).count(), std::memory_order_relaxed);
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    while (nowInCallback.load() == 0 && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
    scheduler.stop();

    assert(nowInCallback.load() != 0);
    const double reactionMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::duration(ranAtNs.load())).count();
    // O bug fazia o evento esperar o prazo do pacing: o tempo que falta para a âncora de parede
    // (taxa 1.0, iniciada no start) alcançar nowBefore. Um limite fixo em ms confundia esse atraso
    // com a latência de escalonamento de uma suíte paralela; o limite é uma fração do prazo medido.
    const double pacingRemainingMs =
        nowBefore / 1e6 - std::chrono::duration<double, std::milli>(scheduledAt - startedAt).count();
    std::printf("  [info] evento atrasado durante o pacing: executado em %.3f ms (prazo do pacing %.1f ms), "
                "relógio %llu -> %llu\n",
                reactionMs, pacingRemainingMs, static_cast<unsigned long long>(nowBefore),
                static_cast<unsigned long long>(nowInCallback.load()));
    assert(pacingRemainingMs > 100.0);           // o cenário precisa de uma espera longa para distinguir
    assert(reactionMs < pacingRemainingMs / 4);  // antes: o prazo inteiro do pacing
    assert(nowInCallback.load() >= nowBefore);   // antes: voltava para nowBefore - 1000
}

void testAdvanceLimitNulloptBehavesLikeNoHook() {
    Scheduler* schedulerPtr = nullptr;
    Scheduler scheduler(2, [&schedulerPtr] {
        schedulerPtr->dirtySet().clear();
        return false;
    });
    schedulerPtr = &scheduler;
    scheduler.setMaximumTimeStepNs(1'000'000);
    scheduler.setRealTimeRate(1.0);
    // nullopt = "nenhum MCU na sessão" -- isola a garantia de que isso se comporta EXATAMENTE como
    // se nenhum hook tivesse sido setado (mesmo limite frouxo do teste original sem hook nenhum).
    scheduler.setAdvanceLimitCallback([] { return std::optional<uint64_t>(std::nullopt); });

    scheduler.start();
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    scheduler.stop();

    assert(scheduler.nowNs() > 0);
    assert(scheduler.nowNs() <= 100'000'000);
}

void testAdvanceLimitAppliesEvenWithUnlimitedRate() {
    Scheduler* schedulerPtr = nullptr;
    Scheduler scheduler(2, [&schedulerPtr] {
        schedulerPtr->dirtySet().clear();
        return false;
    });
    schedulerPtr = &scheduler;
    scheduler.setMaximumTimeStepNs(100'000);
    scheduler.setRealTimeRate(0.0); // ilimitado
    constexpr uint64_t kReferencePositionNs = 5'000'000;
    scheduler.setAdvanceLimitCallback([kReferencePositionNs] {
        return std::optional<uint64_t>(kReferencePositionNs);
    });

    scheduler.start();
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    scheduler.stop();

    // Mesmo sem pacing por taxa nenhum, o teto de posição continua valendo -- mudança deliberada
    // em relação ao hook antigo (PacingRateLimitFn só era chamado com realTimeRate()>0). Usa o teto
    // máximo da folga (20ms) porque em modo ilimitado a calibração de pacingQuantum nunca roda (ela
    // vive dentro do mesmo bloco gated em realTimeRate>0).
    assert(scheduler.nowNs() > 0);
    assert(scheduler.nowNs() <= kReferencePositionNs + 20'000'000);
}

void testAdvanceLimitNoBusySpinWhenPermanentlyCapped() {
    Scheduler* schedulerPtr = nullptr;
    std::atomic<uint64_t> hookCalls{0};
    Scheduler scheduler(2, [&schedulerPtr] {
        schedulerPtr->dirtySet().clear();
        return false;
    });
    schedulerPtr = &scheduler;
    scheduler.setMaximumTimeStepNs(100'000);
    scheduler.setRealTimeRate(1.0);
    scheduler.setAdvanceLimitCallback([&hookCalls] {
        hookCalls.fetch_add(1, std::memory_order_relaxed);
        return std::optional<uint64_t>(uint64_t{0}); // teto travado em 0 pra sempre -- nunca avança
    });

    scheduler.start();
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    scheduler.stop();

    // Numa janela de 200ms com espera de 5ms quando sem espaço pra avançar, esperamos dezenas de
    // chamadas -- nao milhares (o que indicaria busy-spin girando sem dormir).
    assert(hookCalls.load() < 500);
}

void testRepeatedStartStopDoesNotLeakWorkersOrEvents() {
    Scheduler* schedulerPtr = nullptr;
    Scheduler scheduler(2, [&schedulerPtr] {
        schedulerPtr->dirtySet().clear();
        return false;
    });
    schedulerPtr = &scheduler;
    scheduler.setMaximumTimeStepNs(100);
    for (int cycle = 0; cycle < 100; ++cycle) {
        scheduler.start();
        const uint64_t before = scheduler.nowNs();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        while (scheduler.nowNs() == before && std::chrono::steady_clock::now() < deadline)
            std::this_thread::yield();
        assert(scheduler.nowNs() > before);
        scheduler.stop();
        assert(scheduler.pendingEventCount() == 0);
    }
}

void testControlAndTelemetryStayResponsiveDuringNonConvergentSettle() {
    std::atomic<int> settleCalls{0};
    Scheduler scheduler(2, [&] {
        ++settleCalls;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return true; // deliberately leaves dirty set unchanged
    });
    scheduler.markDirty(1);
    scheduler.start();

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (settleCalls.load() == 0 && std::chrono::steady_clock::now() < deadline)
        std::this_thread::yield();
    assert(settleCalls.load() > 0);

    const auto telemetryStart = std::chrono::steady_clock::now();
    const auto telemetry = scheduler.trySynchronized([] { return 42; });
    const auto telemetryElapsed = std::chrono::steady_clock::now() - telemetryStart;
    assert(!telemetry);
    assert(telemetryElapsed < std::chrono::milliseconds(50));

    scheduler.pause();
    const auto stopStart = std::chrono::steady_clock::now();
    scheduler.stop();
    assert(std::chrono::steady_clock::now() - stopStart < std::chrono::seconds(1));
}

// Regressão da .spec 32.5.20: soltar m_mutex ENTRE iterações reduziu os panics do ESP32, mas uma
// ÚNICA chamada longa de settleStep ainda bloqueava markDirty() e, com ela, a thread que drena a
// arena QEMU. O guest continuava medindo tempo virtual dentro de seções críticas e podia disparar
// seu Interrupt WDT. A publicação de dirty precisa terminar sem esperar essa iteração acabar, e o
// Scheduler precisa incorporar a marca antes de declarar convergência.
void testMarkDirtyDoesNotBlockBehindSingleLongSettleIteration() {
    std::atomic<bool> insideLongSettle{false};
    std::atomic<bool> releaseLongSettle{false};
    std::atomic<bool> markerReturned{false};
    std::atomic<bool> pendingDirtyWasSettled{false};
    std::atomic<int> settleCalls{0};
    Scheduler* schedulerPtr = nullptr;
    Scheduler scheduler(4, [&] {
        const int call = ++settleCalls;
        if (call == 1) {
            insideLongSettle.store(true, std::memory_order_release);
            while (!releaseLongSettle.load(std::memory_order_acquire))
                std::this_thread::yield();
        }
        if (schedulerPtr->dirtySet().contains(2)) pendingDirtyWasSettled.store(true);
        schedulerPtr->dirtySet().clear();
        return false;
    });
    schedulerPtr = &scheduler;
    scheduler.markDirty(1);
    scheduler.start();

    const auto enterDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (!insideLongSettle.load(std::memory_order_acquire) &&
           std::chrono::steady_clock::now() < enterDeadline)
        std::this_thread::yield();
    assert(insideLongSettle.load(std::memory_order_acquire));

    std::thread marker([&] {
        scheduler.markDirty(2);
        markerReturned.store(true, std::memory_order_release);
    });
    const auto markerDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
    while (!markerReturned.load(std::memory_order_acquire) &&
           std::chrono::steady_clock::now() < markerDeadline)
        std::this_thread::yield();
    const bool returnedBeforeSettleFinished = markerReturned.load(std::memory_order_acquire);

    releaseLongSettle.store(true, std::memory_order_release);
    marker.join();
    const auto settleDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (!pendingDirtyWasSettled.load(std::memory_order_acquire) &&
           std::chrono::steady_clock::now() < settleDeadline)
        std::this_thread::yield();
    scheduler.stop();

    assert(returnedBeforeSettleFinished);
    assert(pendingDirtyWasSettled.load(std::memory_order_acquire));
    assert(settleCalls.load() >= 2);
}

// Redesign de concorrência 2026-07-19 (ver .claude/plans/idempotent-floating-cat.md) -- cobre
// CommandDrainFn/CommandPendingFn/notifyCommandPending nos três pontos em que a worker precisa
// drenar a fila de comandos externa (SimulationSession::CommandQueue): ociosa, pausada, e presa num
// settle que nunca converge. As duas primeiras são regressão direta de um bug real encontrado
// ANTES de compilar: a implementação inicial só drenava dentro de settleUntilStableLocked(), que
// nunca é alcançado enquanto a worker está parked (ociosa OU pausada) -- editar o circuito nesses
// dois estados (o caso mais comum: montar o circuito antes de apertar "play", ou editar uma
// propriedade com a simulação pausada) travaria para sempre esperando uma iteração de settle que
// não ia acontecer.
void testCommandDrainWhileIdle() {
    std::atomic<int> drainCalls{0};
    std::atomic<bool> pending{false};
    std::atomic<bool> commandApplied{false};
    Scheduler scheduler(2, [] { return false; }); // settle: nunca fica dirty, não-op
    scheduler.setCommandDrainCallback([&] {
        ++drainCalls;
        if (pending.load()) { commandApplied.store(true); pending.store(false); }
    });
    scheduler.setCommandPendingCallback([&] { return pending.load(); });
    scheduler.start(); // events/dirty vazios -- a worker deve parar ociosa quase imediatamente

    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    pending.store(true);
    scheduler.notifyCommandPending();

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (!commandApplied.load() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::yield();
    assert(commandApplied.load());

    // Sem o fix do busy-loop original (drenar SEM reavaliar se dirty/events continuam vazios antes
    // de decidir esperar de novo), a worker nunca voltaria a dormir depois deste comando -- ficaria
    // girando runUntil(mesmoInstante) pra sempre, inflando drainCalls sem limite. Um punhado de
    // chamadas extras é esperado (redrenagem antes de cada tentativa de dormir); milhares em 150ms
    // não.
    const int callsRightAfter = drainCalls.load();
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    const int callsAfterSettling = drainCalls.load();
    scheduler.stop();
    assert(callsAfterSettling - callsRightAfter < 50);
}

void testCommandDrainWhilePaused() {
    std::atomic<bool> pending{false};
    std::atomic<bool> commandApplied{false};
    Scheduler scheduler(2, [] { return false; });
    scheduler.setCommandDrainCallback([&] {
        if (pending.load()) { commandApplied.store(true); pending.store(false); }
    });
    scheduler.setCommandPendingCallback([&] { return pending.load(); });
    scheduler.start();
    scheduler.pause();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    assert(scheduler.isPaused());

    pending.store(true);
    scheduler.notifyCommandPending();

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (!commandApplied.load() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::yield();

    const bool stillPaused = scheduler.isPaused(); // drenar não deve alterar o estado de pausa
    scheduler.stop();
    assert(commandApplied.load());
    assert(stillPaused);
}

// Achado ao vivo 2026-07-27 (.spec 32.5.5): stop() logo após pause()+drenagem travava
// `m_thread.join()` pra sempre em ~60% das execuções (perda de wakeup real -- `m_running.store(false)`
// seguido de `notify_all()` sem segurar `m_mutex` corre contra a janela entre a worker reavaliar o
// predicado de `m_wake.wait(lock, predicate)` como falso e efetivamente registrar a espera; ver
// comentário de `Scheduler::stop()`). `testCommandDrainWhilePaused()` acima cobre a MESMA sequência,
// mas uma única execução só reproduzia a corrida em ~60% das vezes -- insuficiente para pegar uma
// regressão de forma confiável. Repete muitas vezes pra tornar a regressão praticamente certa de
// aparecer. IMPORTANTE: se `stop()` REALMENTE travar (a própria regressão que este teste existe pra
// pegar), chamá-lo direto na thread do teste travaria a suíte inteira pra sempre -- cada iteração
// roda a sequência numa thread própria e só espera por ela com prazo; se o prazo estourar, a
// thread trava (ela é dada como perdida -- não há como cancelar uma std::thread real), mas o
// PROCESSO DE TESTE falha e termina, em vez de travar pra sempre esperando por ela.
void testPauseThenStopNeverHangsAcrossManyIterations() {
    constexpr int kIterations = 200;
    for (int i = 0; i < kIterations; ++i) {
        std::atomic<bool> finished{false};
        std::thread worker([&finished] {
            std::atomic<bool> pending{false};
            std::atomic<bool> commandApplied{false};
            Scheduler scheduler(2, [] { return false; });
            scheduler.setCommandDrainCallback([&] {
                if (pending.load()) { commandApplied.store(true); pending.store(false); }
            });
            scheduler.setCommandPendingCallback([&] { return pending.load(); });
            scheduler.start();
            scheduler.pause();
            pending.store(true);
            scheduler.notifyCommandPending();

            const auto drainDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
            while (!commandApplied.load() && std::chrono::steady_clock::now() < drainDeadline)
                std::this_thread::yield();
            assert(commandApplied.load());

            scheduler.stop();
            finished.store(true, std::memory_order_release);
        });

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (!finished.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));

        if (!finished.load(std::memory_order_acquire)) {
            std::fprintf(stderr,
                "FALHOU: pause()+drain+stop() travou na iteracao %d (regressao da corrida "
                "de perda de wakeup corrigida em 2026-07-27, ver Scheduler::stop())\n", i);
            std::fflush(stderr);
            std::abort(); // a worker fica presa pra sempre (thread real, sem cancelamento) -- aborta
                          // o processo de teste em vez de travar pra sempre esperando por ela.
        }
        worker.join();
    }
}

void testCommandDrainDuringNonConvergentSettle() {
    std::atomic<int> settleCalls{0};
    std::atomic<bool> pending{false};
    std::atomic<bool> commandApplied{false};
    Scheduler scheduler(2, [&] {
        ++settleCalls;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return true; // nunca converge de propósito (dirty nunca esvazia)
    });
    scheduler.setCommandDrainCallback([&] {
        if (pending.load()) { commandApplied.store(true); pending.store(false); }
    });
    scheduler.markDirty(1);
    scheduler.start();

    const auto readyDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (settleCalls.load() == 0 && std::chrono::steady_clock::now() < readyDeadline)
        std::this_thread::yield();
    assert(settleCalls.load() > 0);

    // O settle já está girando de verdade -- settleUntilStableLocked() já redrena a cada iteração
    // (mesmo raciocínio do check de m_stopRequested), então nem precisa de notify aqui.
    pending.store(true);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (!commandApplied.load() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::yield();

    scheduler.pause();
    scheduler.stop();
    assert(commandApplied.load());
}

} // namespace

void testSpeedChangeInterruptsOldPacingDeadline() {
  for (double rate : {1.0, 1.5, 2.0, 2.5, 3.0, 5.0, 0.0}) {
    Scheduler scheduler(2, [] { return false; });
    scheduler.setMaximumTimeStepNs(1'000'000);
    scheduler.setRealTimeRate(0.001);
    std::atomic<unsigned> completed{0};
    std::vector<uint64_t> observed;
    for (unsigned i = 1; i <= 5; ++i) {
        const uint64_t timestamp = i * 10'000'000ULL;
        scheduler.scheduleAt(timestamp, [&, timestamp] {
            observed.push_back(scheduler.nowNs());
            assert(observed.back() == timestamp);
            completed.fetch_add(1, std::memory_order_release);
        });
    }
    scheduler.start();
    // The old deadline is roughly one second per 1 ms virtual step.
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    assert(completed.load(std::memory_order_acquire) == 0);
    scheduler.setRealTimeRate(rate);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    while (completed.load(std::memory_order_acquire) != 5 && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    scheduler.stop();
    assert(completed.load(std::memory_order_acquire) == 5);
    assert((observed == std::vector<uint64_t>{10'000'000, 20'000'000, 30'000'000, 40'000'000, 50'000'000}));
  }
}

void testFlowControlStopsAnOpenSynchronousRun() {
    Scheduler scheduler(1,[]{return false;});
    scheduler.configureAdaptiveTimeStep(10,1,false);scheduler.setMaximumTimeStepNs(10);
    uint64_t permitted=30;
    scheduler.setFlowControlCallback([&]{return scheduler.nowNsUnlocked()<permitted;});
    bool atHold=false,future=false;
    scheduler.scheduleAt(30,[&]{atHold=true;});scheduler.scheduleAt(40,[&]{future=true;});
    scheduler.runUntil(100);
    assert(scheduler.nowNs()==30 && atHold && !future);
    scheduler.scheduleAt(30,[&]{atHold=false;});
    scheduler.runUntil(100);
    assert(scheduler.nowNs()==30 && !atHold && !future);
    permitted=1000;scheduler.runUntil(100);
    assert(scheduler.nowNs()==100 && future);
    std::puts("FLOW_SYNCHRONOUS current=30 future=40 target=100 held=1 resumed=1");
}

void testConsumerDeadlineCapsLargeSynchronousSteps() {
    Scheduler scheduler(1,[]{return false;});
    scheduler.configureAdaptiveTimeStep(1000,1,false);scheduler.setMaximumTimeStepNs(1000);
    uint64_t limit=37;
    scheduler.setConsumerAdvanceLimitCallback([&]() -> std::optional<uint64_t> {
        return limit==UINT64_MAX ? std::nullopt : std::optional<uint64_t>(limit);
    });
    std::vector<uint64_t> events;
    for(uint64_t time:{37,38,61,62}) scheduler.scheduleAt(time,[&,time]{events.push_back(scheduler.nowNs());assert(events.back()==time);});
    scheduler.runUntil(1000);assert(scheduler.nowNs()==37 && (events==std::vector<uint64_t>{37}));
    scheduler.scheduleAt(37,[&]{events.push_back(37);});
    scheduler.runUntil(1000);assert(scheduler.nowNs()==37 && events.size()==2);
    limit=61;scheduler.runUntil(1000);assert(scheduler.nowNs()==61 && events.back()==61);
    limit=20;scheduler.runUntil(1000);assert(scheduler.nowNs()==61 && events.size()==4);
    limit=UINT64_MAX;scheduler.runUntil(100);assert(scheduler.nowNs()==100 && events.back()==62);
    assert(scheduler.consumerAdvanceLimitNs()==UINT64_MAX);
    std::puts("CONSUMER_SYNC largeStep=1000 first=37 second=61 noRewind=1 sameInstant=1 unbounded=1");
}

void testConsumerDeadlineHoldsArtifactsAndServesCommands() {
    for(double rate:{1.0,1.5,2.0,2.5,3.0,0.0}) {
        std::atomic<uint64_t> limit{0},artifactTime{0};std::atomic<unsigned> drives{0},applied{0},events{0};
        std::atomic<bool> pending{false};
        Scheduler scheduler(1,[]{return false;});scheduler.setMaximumTimeStepNs(0);scheduler.setRealTimeRate(rate);
        scheduler.setConsumerAdvanceLimitCallback([&]{return std::optional<uint64_t>(limit.load());});
        scheduler.setExactAdvanceLimitCallback([&]{return std::optional<uint64_t>(artifactTime.load());});
        scheduler.setCommandPendingCallback([&]{return pending.load();});
        scheduler.setCommandDrainCallback([&]{if(pending.exchange(false)) ++applied;});
        scheduler.setArtifactPort({[]{},[]{return false;},[](bool){},[]{return false;},[&]{
            ++drives;artifactTime.store(scheduler.consumerAdvanceLimitNs());scheduler.notifyAdvanceLimitChanged();return true;
        }});
        scheduler.scheduleAt(3'000'000,[&]{++events;});scheduler.scheduleAt(6'000'000,[&]{++events;});
        const auto wait=[&](const auto& ready) {
            const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(2);
            while(!ready() && std::chrono::steady_clock::now()<until) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            assert(ready());
        };
        scheduler.start();wait([&]{return scheduler.flowControlWaiting();});
        assert(scheduler.nowNs()==0 && drives.load()==0);
        pending.store(true);scheduler.notifyCommandPending();wait([&]{return applied.load()==1;});
        limit.store(3'000'000);scheduler.notifyAdvanceLimitChanged();
        wait([&]{return scheduler.nowNs()==3'000'000 && scheduler.flowControlWaiting();});
        assert(drives.load()==1 && events.load()==1);
        scheduler.pause();limit.store(6'000'000);scheduler.notifyAdvanceLimitChanged();
        pending.store(true);scheduler.notifyCommandPending();wait([&]{return applied.load()==2;});
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        assert(scheduler.nowNs()==3'000'000 && drives.load()==1 && scheduler.isPaused());
        scheduler.resume();wait([&]{return scheduler.nowNs()==6'000'000 && scheduler.flowControlWaiting();});
        assert(drives.load()==2 && events.load()==2);scheduler.stop();
        std::printf("CONSUMER_WORKER rate=%.2f zeroHold=1 grants=2 commands=2 pause=1 stop=1\n",rate);
    }
}

void testSettledTimersWaitForAcceptedPublishedState() {
    Scheduler* self=nullptr;int board=0,publishedBoard=-1;uint64_t committed=0,published=0;
    unsigned rejected=0,called=0;
    Scheduler scheduler(1,[&]{self->dirtySet().clear();return false;});self=&scheduler;
    scheduler.setMaximumTimeStepNs(10);scheduler.configureAdaptiveTimeStep(10,1,true);
    scheduler.setTimeStepCallbacks([](uint64_t,uint64_t){},[&](uint64_t,uint64_t to,bool boundary){
        if(!boundary && !rejected){++rejected;return Scheduler::TimeStepDecision{false,4,true};}
        committed=to;return Scheduler::TimeStepDecision{true,0,true};
    });
    scheduler.setStableStepCallback([&](uint64_t at){published=at;publishedBoard=board;});
    scheduler.setAcceptedInputsCallback([&](uint64_t at){assert(committed==at);});
    auto first=Scheduler::makeSettledTimer([&]{
        assert(rejected==1 && committed==25 && published==25 && publishedBoard==1 && called++==0);
        board=2;scheduler.markDirty(0);
        scheduler.scheduleAt(25,[&]{board=3;scheduler.markDirty(0);});
    });
    auto second=Scheduler::makeSettledTimer([&]{assert(published==25 && publishedBoard==3 && called++==1);});
    scheduler.setTimer(first,25,LockstepSync::Quiet,1);scheduler.setTimer(second,25,LockstepSync::Quiet,1);
    // Queued after the settled timers, but it must settle before either reads.
    scheduler.scheduleAt(25,[&]{board=1;scheduler.markDirty(0);});
    scheduler.runUntil(25);assert(called==2);
    std::printf("SETTLED_TIMER accepted=1 rollback=1 inputsFirst=1 fifo=1 intermediateSettle=1 unlocked=1\n");
}
void testSettledTimersSurvivePauseAndResetClearsThem() {
    unsigned called=0;bool pauseOnce=true;
    Scheduler scheduler(1,[]{return false;});
    scheduler.setStableStepCallback([&](uint64_t at){if(at==10 && pauseOnce){pauseOnce=false;scheduler.pause();}});
    auto timer=Scheduler::makeSettledTimer([&]{++called;assert(scheduler.nowNs()==10);});
    scheduler.setTimer(timer,10,LockstepSync::Quiet,1);scheduler.runUntil(10);
    assert(called==0 && scheduler.isPaused() && scheduler.pendingEventCount()==1);
    scheduler.resume();scheduler.runUntil(10);assert(called==1);
    scheduler.setTimer(timer,50,LockstepSync::Quiet,2);scheduler.reset();scheduler.runUntil(50);
    assert(called==1 && scheduler.pendingEventCount()==0);
    std::printf("SETTLED_TIMER pause=retained resume=1 reset=cleared\n");
}
void testSettledTimerDoesNotBlockInputNeededToConverge() {
    bool stable=false;unsigned called=0;Scheduler* self=nullptr;
    Scheduler scheduler(1,[&]{assert(stable);self->dirtySet().clear();return false;});self=&scheduler;
    auto timer=Scheduler::makeSettledTimer([&]{assert(stable);++called;});
    scheduler.setTimer(timer,0,LockstepSync::Quiet,1);
    scheduler.scheduleAt(0,[&]{stable=true;scheduler.markDirty(0);});
    scheduler.runUntil(0);assert(called==1);
    std::printf("SETTLED_TIMER convergenceInputBehindTimer=1\n");
}
void testOwnerTasksRunPausedUnlockedAndPropagateErrors() {
    Scheduler scheduler(1,[]{return false;});scheduler.pause();scheduler.start();
    auto task=scheduler.submitOwnerTask([&]{
        assert(scheduler.isCurrentThreadWorker());scheduler.synchronized([&]{assert(scheduler.nowNsUnlocked()==0);});
        scheduler.scheduleAt(10,[]{});
    });
    assert(task.wait_for(std::chrono::seconds(2))==std::future_status::ready);task.get();
    auto failed=scheduler.submitOwnerTask([]{throw std::runtime_error("owner task test");});
    bool caught=false;try{failed.get();}catch(const std::runtime_error&){caught=true;}
    assert(caught && scheduler.isPaused() && scheduler.nowNs()==0);scheduler.stop();
    std::printf("OWNER_TASK paused=1 unlocked=1 worker=1 futureError=1 timeUnchanged=1\n");
}
void testStopCancelsPendingOwnerTaskPromises() {
    Scheduler scheduler(1,[]{return false;});scheduler.pause();scheduler.start();
    std::promise<void> entered,release;auto gate=release.get_future();
    auto first=scheduler.submitOwnerTask([&]{entered.set_value();gate.wait();});entered.get_future().wait();
    auto pending=scheduler.submitOwnerTask([]{assert(false && "cancelled task executed");});
    std::thread stop([&]{scheduler.stop();});
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
    while(scheduler.isRunning()){assert(std::chrono::steady_clock::now()<deadline);std::this_thread::yield();}
    release.set_value();stop.join();first.get();bool broken=false;
    try{pending.get();}catch(const std::future_error& e){broken=e.code()==std::make_error_code(std::future_errc::broken_promise);}
    assert(broken);std::printf("OWNER_TASK stopCancelsPending=1 brokenPromise=1\n");
}
void testAcceptedInputsSettleBeforePublication() {
    unsigned model=0, electrical=0, samples=0, publications=0;
    Scheduler* self=nullptr;
    Scheduler scheduler(1,[&]{electrical=model;self->dirtySet().clear();return false;});self=&scheduler;
    scheduler.setAcceptedInputsCallback([&](uint64_t at){
        assert(at==0 || at==10);
        // Two coupled models need multiple accepted electrical snapshots.
        const unsigned target=at==0?2:4;
        if(electrical<target){model=electrical+1;scheduler.dirtySet().insert(0);}
    });
    scheduler.setStableStepCallback([&](uint64_t at){
        assert(electrical==(at==0?2:4));++publications;
    });
    scheduler.markDirty(0);scheduler.runUntil(0);assert(electrical==2 && publications==1);
    auto sample=Scheduler::makeSettledTimer([&]{assert(electrical==4 && publications>=2);++samples;});
    scheduler.setTimer(sample,10,LockstepSync::Quiet,1);scheduler.runUntil(10);
    assert(samples==1);
    std::printf("ACCEPTED_INPUTS initial=1 feedback=1 sameTimestamp=1 publicationAfterSettle=1\n");
}
void testAcceptedInputsNonconvergenceWithholdsPublication() {
    Scheduler* self=nullptr;unsigned published=0,sampled=0,calls=0;
    Scheduler scheduler(1,[&]{self->dirtySet().clear();return false;});self=&scheduler;
    scheduler.setMaxNonLinearIterations(3);
    scheduler.setAcceptedInputsCallback([&](uint64_t){++calls;scheduler.dirtySet().insert(0);});
    scheduler.setStableStepCallback([&](uint64_t){++published;});
    auto sample=Scheduler::makeSettledTimer([&]{++sampled;});
    scheduler.setTimer(sample,0,LockstepSync::Quiet,1);scheduler.markDirty(0);
    // Pause through the command drain after the bounded reconciliation failed.
    scheduler.setCommandDrainCallback([&]{if(calls>=4)scheduler.pause();});
    scheduler.runUntil(0);assert(!published && !sampled && calls==4);
    assert(scheduler.pendingEventCount()==1);
    scheduler.setAcceptedInputsCallback({});scheduler.setCommandDrainCallback({});
    scheduler.resume();scheduler.runUntil(0);assert(published && sampled==1);
    std::printf("ACCEPTED_INPUTS nonconvergent=bounded publicationWithheld=1 sampleRetained=1\n");
}
int main() {
    testAcceptedInputsSettleBeforePublication();
    testAcceptedInputsNonconvergenceWithholdsPublication();
    testOwnerTasksRunPausedUnlockedAndPropagateErrors();
    testStopCancelsPendingOwnerTaskPromises();
    testSettledTimersWaitForAcceptedPublishedState();
    testSettledTimersSurvivePauseAndResetClearsThem();
    testSettledTimerDoesNotBlockInputNeededToConverge();
    testConsumerDeadlineCapsLargeSynchronousSteps();
    testConsumerDeadlineHoldsArtifactsAndServesCommands();
    testFlowControlStopsAnOpenSynchronousRun();
    testSpeedChangeInterruptsOldPacingDeadline();
    testTimersMoveInPlace();
    testTimerOrderMatchesReference();
    testQuietTimersDoNotCutTheTimeStep();
    testRejectedStepKeepsTimersInThePast();
    testOrderedEvents();
    testSameTimestampIsDeterministic();
    testDirtyDuplicateOnce();
    testResetClearsEventsAndDirty();
    testStopDoesNotBlock();
    testAsyncModeAdvancesWithoutScheduledEvents();
    testRealTimeRateCapsVirtualAdvanceWithoutFixedDelay();
    testAdvanceLimitCapsElectricalAdvance();
    testAdvanceLimitLiftsImmediatelyWhenReferenceMoves();
    testExactAdvanceLimitHasNoLeadAndAdvancesWithoutEvents();
    testDueEventRunsWithoutRoomToAdvance();
    testSoftEventsStayOutOfTheHardHorizon();
    testEventsAreSoftUnlessDeclaredHard();
    testRealTimeScheduleFollowsTheWallClockWithBoundedLag();
    testRealTimeScheduleKeepsWallClockPaceWhenTheGuestStaysSlow();
    testAdvanceLimitChangeDuringCycleIsNotLost();
    testLateEventEndsPacingSleepWithoutMovingTimeBack();
    testAdvanceLimitNulloptBehavesLikeNoHook();
    testAdvanceLimitAppliesEvenWithUnlimitedRate();
    testAdvanceLimitNoBusySpinWhenPermanentlyCapped();
    testRepeatedStartStopDoesNotLeakWorkersOrEvents();
    testControlAndTelemetryStayResponsiveDuringNonConvergentSettle();
    testMarkDirtyDoesNotBlockBehindSingleLongSettleIteration();
    testCommandDrainWhileIdle();
    testCommandDrainWhilePaused();
    testCommandDrainDuringNonConvergentSettle();
    testPauseThenStopNeverHangsAcrossManyIterations();

    std::printf("OK: Scheduler ordered events, deterministic tie-break, dirty, reset, stop, command queue drain (idle/paused/non-convergent).\n");
    return 0;
}
