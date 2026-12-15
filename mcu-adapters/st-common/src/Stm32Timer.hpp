/* A forma de onda de um timer do STM32 nos pinos: OCx e OCxN, o tempo morto e o break (RM0090 17.3 e 18.3).
 *
 * O QEMU (hw/timer/stm32_timer.c) tem os registradores, o preload, o contador de repeticao, os modos escravos e as
 * interrupcoes, e conta o resultado em palavras (include/hw/timer/stm32_timer.h): onde o contador esta', o relogio, o
 * periodo e o que cada canal compara. Aqui so' se calcula o nivel num instante e o instante da proxima borda. O contador
 * e' uma fase: ciclos do relogio do timer desde o comeco do periodo, a mesma conta do QEMU.
 *
 * Nada e' feito por periodo: sem ninguem olhando o pino, uma onda nao custa nada. */
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <utility>

#include "Stm32Chip.hpp"
#include "lasecsimul/mcu_abi.h"

namespace stm32 {

inline constexpr uint64_t kNoEdge = LSDN_QEMU_MODULE_NO_WAKEUP;
inline constexpr int64_t kNoPhase = INT64_MAX;

// As palavras e os bits de include/hw/timer/stm32_timer.h.
enum TimerWord : uint32_t { kPhaseWord, kClockWord, kPeriodWord, kOutputWord, kInputsWord, kChannelWord, kTimerWords = kChannelWord + 4 };
inline constexpr uint64_t kStaged = 1ull << 63; // vale a partir do proximo evento de atualizacao (o fim do periodo)
inline constexpr uint64_t kMore = 1ull << 62;   // a palavra seguinte e' do mesmo instante: valem todas juntas
inline constexpr uint64_t kClockRun = 1ull << 48, kClockCentre = 1ull << 49, kClockDown = 1ull << 50;
inline constexpr uint64_t kOutputMoe = 1ull << 32, kOutputOssi = 1ull << 33, kOutputOssr = 1ull << 34;
inline constexpr uint64_t kChannelEnable = 1ull << 35, kChannelInvert = 1ull << 36, kChannelNEnable = 1ull << 37,
                          kChannelNInvert = 1ull << 38, kChannelIdle = 1ull << 39, kChannelNIdle = 1ull << 40, kChannelRef = 1ull << 41;
// Os pinos de entrada de um timer: TI1 a TI4 nos bits 0-3.
enum TimerInput : uint32_t { kInputEtr = 4, kInputBkin = 5, kTimerInputs = 6 };

enum OutputMode : uint32_t { kFrozen, kActiveOnMatch, kInactiveOnMatch, kToggle, kForceLow, kForceHigh, kPwm1, kPwm2 };

struct TimerChannel {
    uint64_t control = 0; // kChannel* e o modo em [34:32]
    uint32_t ccr = 0;
    std::optional<uint32_t> nextCcr;
    bool ref = false; // OCxREF no ultimo instante calculado
    uint64_t refSinceNs = 0;

    uint32_t mode() const { return static_cast<uint32_t>(control >> 32) & 7u; }
    bool has(uint64_t bit) const { return (control & bit) != 0; }
    bool matches() const { return mode() >= kActiveOnMatch && mode() <= kToggle; }
};

struct TimerWave {
    uint32_t counterMask = 0xFFFF;
    uint32_t hz = 0, psc = 0, arr = 0xFFFF;
    bool run = false, centre = false, down = false;
    std::optional<uint32_t> nextPsc, nextArr;
    int64_t nextAtPhase = kNoPhase; // o evento de atualizacao em que os next* passam a valer
    int64_t phase = 0;              // a fase em baseNs
    uint64_t baseNs = 0;
    int64_t seen = 0;               // ate' onde as comparacoes ja' entraram em `ref`
    uint64_t output = kOutputMoe;   // kOutput* e o tempo morto, em ciclos, em [31:0]
    uint32_t inputs = 0;            // as entradas cujas bordas o guest espera
    std::array<TimerChannel, 4> channels{};
    // As palavras de um mesmo instante, ate' a ultima.
    std::array<uint64_t, kTimerWords> incoming{};
    uint32_t incomingMask = 0;
    uint64_t incomingPhaseNs = 0;

    bool running() const { return run && arr != 0 && hz != 0; } // com ARR = 0 o contador para (18.4.12)
    int64_t tick() const { return static_cast<int64_t>(psc) + 1; }
    int64_t period() const { return tick() * (centre ? 2 * static_cast<int64_t>(arr) : static_cast<int64_t>(arr) + 1); }
    int64_t overflowSpan() const { return centre ? period() / 2 : period(); }
};

// ---- A fase

inline int64_t floorDiv(int64_t a, int64_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

inline int64_t cyclesIn(uint64_t ns, uint32_t hz) {
    return static_cast<int64_t>(ns / 1'000'000'000u * hz + ns % 1'000'000'000u * hz / 1'000'000'000u);
}
inline uint64_t nsFor(int64_t cycles, uint32_t hz) { // o primeiro instante em que tantos ciclos ja' passaram
    const uint64_t c = static_cast<uint64_t>(std::max<int64_t>(cycles, 0));
    return c / hz * 1'000'000'000u + (c % hz * 1'000'000'000u + hz - 1) / hz;
}
inline int64_t phaseAt(const TimerWave& w, uint64_t nowNs) {
    return w.running() && nowNs > w.baseNs ? w.phase + cyclesIn(nowNs - w.baseNs, w.hz) : w.phase;
}
inline uint64_t instantOf(const TimerWave& w, int64_t phase) { return w.baseNs + nsFor(phase - w.phase, w.hz); }

inline int64_t eventAfter(int64_t first, int64_t period, int64_t after) {
    return after < first ? first : first + ((after - first) / period + 1) * period;
}
inline int64_t eventsBetween(int64_t first, int64_t period, int64_t after, int64_t until) { // em (after, until]
    return until < first ? 0 : (until - first) / period + 1 - (after < first ? 0 : (after - first) / period + 1);
}

// ---- OCxREF

inline bool isFalling(const TimerWave& w, int64_t phase) {
    const int64_t ticks = floorDiv(phase, w.tick());
    return w.centre && w.arr != 0 && (ticks < 0 || ticks >= w.arr);
}
inline uint32_t countOf(const TimerWave& w, int64_t phase) {
    const int64_t arr = w.arr, ticks = floorDiv(phase, w.tick());
    if (w.centre) return static_cast<uint32_t>(ticks < 0 ? -ticks : ticks <= arr ? ticks : 2 * arr - ticks);
    return static_cast<uint32_t>(w.down ? arr - ticks : ticks) & w.counterMask;
}
inline bool refAt(const TimerWave& w, const TimerChannel& c, int64_t phase) {
    const uint32_t mode = c.mode();
    if (mode != kPwm1 && mode != kPwm2) return mode == kForceHigh || (mode != kForceLow && c.ref);
    const uint32_t count = countOf(w, phase);
    return (w.down || isFalling(w, phase) ? count <= c.ccr : count < c.ccr) == (mode == kPwm1);
}

// As fases do periodo em que o contador encontra o CCR (dos modos que reagem a isso); na ida e volta, duas.
inline std::array<int64_t, 2> matchPhases(const TimerWave& w, const TimerChannel& c) {
    const int64_t arr = w.arr, ccr = c.ccr, tick = w.tick();
    if (!w.centre) return {ccr > arr ? -1 : (w.down ? arr - ccr : ccr) * tick, -1};
    if (ccr > arr) return {-1, -1};
    return {ccr * tick, ccr == 0 || ccr == arr ? -1 : (2 * arr - ccr) * tick};
}

inline void countMatches(TimerWave& w, int64_t after, int64_t until) {
    for (TimerChannel& c : w.channels) {
        if (!c.matches()) continue;
        int64_t matches = 0;
        for (const int64_t at : matchPhases(w, c))
            if (at >= 0) matches += eventsBetween(at, w.period(), after, until);
        if (matches == 0) continue;
        if (c.mode() == kToggle) c.ref = c.ref != ((matches & 1) != 0);
        else c.ref = c.mode() == kActiveOnMatch;
    }
}

// A proxima fase em que OCxREF muda sozinho.
inline int64_t nextRefChange(const TimerWave& w, const TimerChannel& c) {
    const int64_t period = w.period();
    int64_t next = kNoPhase;
    if (c.matches()) {
        for (const int64_t at : matchPhases(w, c))
            if (at >= 0) next = std::min(next, eventAfter(at, period, w.seen));
        return next;
    }
    if (c.mode() != kPwm1 && c.mode() != kPwm2) return next;
    const int64_t arr = w.arr, ccr = std::min<int64_t>(c.ccr, arr), tick = w.tick();
    const bool now = refAt(w, c, w.seen);
    for (const int64_t at : {int64_t(0), (w.down ? arr - ccr : ccr) * tick, w.centre ? (2 * arr - ccr) * tick : int64_t(-1)}) {
        if (at < 0) continue;
        const int64_t phase = eventAfter(at, period, w.seen);
        if (phase < next && refAt(w, c, phase - floorDiv(phase, period) * period) != now) next = phase;
    }
    return next;
}

// ---- O tempo passa

// No evento de atualizacao os valores que esperavam passam a valer; o contador recomeca no periodo novo.
inline void applyNext(TimerWave& w) {
    const int64_t at = w.nextAtPhase;
    w.nextAtPhase = kNoPhase;
    for (TimerChannel& c : w.channels)
        if (c.nextCcr) c.ccr = *std::exchange(c.nextCcr, std::nullopt);
    if (w.centre && at != w.period()) return; // no topo, o contador segue da mesma fase
    w.phase -= at;
    if (w.nextPsc) w.psc = *std::exchange(w.nextPsc, std::nullopt);
    if (w.nextArr) w.arr = *std::exchange(w.nextArr, std::nullopt);
    if (!w.running()) w.phase = 0;
}

// Tudo ate' `nowNs`: as comparacoes, o evento de atualizacao, e o nivel de OCxREF de cada canal.
inline void timerAdvance(TimerWave& w, uint64_t nowNs) {
    int64_t phase = phaseAt(w, nowNs);
    if (w.running()) {
        if (phase >= w.nextAtPhase) {
            const int64_t at = w.nextAtPhase, old = w.phase;
            countMatches(w, w.seen, at - 1);
            applyNext(w);
            w.seen = at - 1 + (w.phase - old);
            phase = phaseAt(w, nowNs);
        }
        if (w.running()) {
            countMatches(w, w.seen, phase);
            if (phase >= w.period() && w.nextAtPhase == kNoPhase) {
                const int64_t whole = phase / w.period() * w.period();
                w.phase -= whole;
                phase -= whole;
            }
        }
    }
    w.seen = phase;
    for (TimerChannel& c : w.channels) {
        const bool ref = refAt(w, c, phase);
        if (ref != c.ref) c.refSinceNs = nowNs;
        c.ref = ref;
    }
}

inline bool hasDeadTime(const TimerWave& w, const TimerChannel& c) {
    return (w.output & 0xFFFFFFFFu) != 0 && c.has(kChannelEnable) && c.has(kChannelNEnable) && (w.output & kOutputMoe) != 0;
}

// O nivel que o timer poe no pino do canal (ou no complementar), no instante do ultimo timerAdvance (tabelas 95 e 99).
inline PadLevel timerOutput(const TimerWave& w, uint32_t channel, bool complementary, uint64_t nowNs) {
    const TimerChannel& c = w.channels[channel];
    const bool own = c.has(complementary ? kChannelNEnable : kChannelEnable), other = c.has(complementary ? kChannelEnable : kChannelNEnable);
    const bool invert = c.has(complementary ? kChannelNInvert : kChannelInvert);
    if (!own && !other) return {};
    if ((w.output & kOutputMoe) == 0)
        return {(w.output & kOutputOssi) != 0, c.has(complementary ? kChannelNIdle : kChannelIdle)};
    if (!own) return {(w.output & kOutputOssr) != 0, invert};
    bool active = complementary && other ? !c.ref : c.ref; // sozinho, OCxN segue OCxREF
    if (active && hasDeadTime(w, c) && nowNs < c.refSinceNs + nsFor(static_cast<int64_t>(w.output & 0xFFFFFFFFu), w.hz))
        active = false;
    return {true, active != invert};
}

// O instante da proxima borda em algum dos canais da mascara, depois do ultimo timerAdvance.
inline uint64_t timerNextEdgeNs(const TimerWave& w, uint32_t channelMask, uint64_t nowNs) {
    uint64_t next = kNoEdge;
    if (channelMask == 0) return next;
    if (w.running() && w.nextAtPhase != kNoPhase) next = instantOf(w, w.nextAtPhase);
    for (uint32_t i = 0; i < w.channels.size(); ++i) {
        const TimerChannel& c = w.channels[i];
        if ((channelMask & (1u << i)) == 0 || !(c.has(kChannelEnable) || c.has(kChannelNEnable))) continue;
        if (w.running()) {
            const int64_t phase = nextRefChange(w, c);
            if (phase != kNoPhase) next = std::min(next, instantOf(w, phase));
        }
        if (hasDeadTime(w, c)) {
            const uint64_t end = c.refSinceNs + nsFor(static_cast<int64_t>(w.output & 0xFFFFFFFFu), w.hz);
            if (end > nowNs) next = std::min(next, end);
        }
    }
    return next;
}

// ---- O que o QEMU conta

inline void applyWord(TimerWave& w, uint32_t word, uint64_t value, uint64_t nowNs) {
    const bool staged = (value & kStaged) != 0;
    const uint32_t low = static_cast<uint32_t>(value);
    switch (word) {
    case kPhaseWord:
        w.phase = static_cast<int64_t>(value << 2) >> 2; // 62 bits com sinal
        w.baseNs = w.incomingPhaseNs;
        w.seen = w.phase;
        w.nextAtPhase = kNoPhase;
        return;
    case kClockWord:
        if (staged) {
            w.nextPsc = static_cast<uint32_t>(value >> 32) & 0xFFFFu;
            return;
        }
        w.hz = low;
        w.psc = static_cast<uint32_t>(value >> 32) & 0xFFFFu;
        w.nextPsc.reset();
        w.run = (value & kClockRun) != 0;
        w.centre = (value & kClockCentre) != 0;
        w.down = (value & kClockDown) != 0;
        return;
    case kPeriodWord:
        if (staged) {
            w.nextArr = low;
        } else {
            w.arr = low;
            w.nextArr.reset();
        }
        return;
    case kOutputWord: w.output = value; return;
    case kInputsWord: w.inputs = low; return;
    default: {
        TimerChannel& c = w.channels[word - kChannelWord];
        if (staged) {
            c.nextCcr = low;
            return;
        }
        c.control = value;
        c.ccr = low;
        c.nextCcr.reset();
        if (c.mode() == kFrozen || c.matches()) {
            const bool ref = c.has(kChannelRef);
            if (ref != c.ref) c.refSinceNs = nowNs;
            c.ref = ref;
        }
        return;
    }
    }
}

// Uma palavra do QEMU. true: com ela o instante ficou completo, e a onda ja' e' a nova.
inline bool timerWrite(TimerWave& w, uint32_t word, uint64_t value, uint64_t nowNs) {
    if (word >= kTimerWords) return false;
    w.incoming[word] = value;
    w.incomingMask |= 1u << word;
    if (word == kPhaseWord) w.incomingPhaseNs = nowNs;
    if ((value & kMore) != 0) return false;
    timerAdvance(w, nowNs);
    for (uint32_t i = 0; i < kTimerWords; ++i)
        if ((w.incomingMask & (1u << i)) != 0) applyWord(w, i, w.incoming[i] & ~kMore, nowNs);
    w.incomingMask = 0;
    bool waiting = w.nextPsc || w.nextArr;
    for (const TimerChannel& c : w.channels) waiting = waiting || c.nextCcr;
    if (waiting && w.running() && w.nextAtPhase == kNoPhase)
        w.nextAtPhase = eventAfter(w.centre ? 0 : w.period(), w.overflowSpan(), phaseAt(w, nowNs));
    timerAdvance(w, nowNs);
    return true;
}

} // namespace stm32
