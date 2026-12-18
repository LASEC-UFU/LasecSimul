/*
 * O adaptador de um STM32 (docs/79): o que os registradores do chip fazem nos pinos do circuito.
 *
 * O QEMU (hw/arm/stm32f405_simul.c) e' a fonte de verdade dos registradores, das flags, das interrupcoes e do RCC.
 * Aqui so' ha' o que acontece no fio: quem dirige cada pino (MODER, OTYPER, ODR e a funcao alternativa), o resistor
 * interno, o nivel que o pino le, e os bits de cada quadro da USART e do SPI no tempo deles. As escritas chegam com o valor
 * efetivo (o BSRR ja' como ODR, as travas do LCKR aplicadas); as frequencias dos barramentos chegam calculadas.
 *
 * O snapshot (get_guest_inputs): palavra 0 = pads das portas A-D (A nos bits 0-15), 1 = E-H; 2 a 5 = a tensao dos pinos
 * do ADC em 0,1 mV, quatro por palavra, na ordem dos canais; bit 32 da 12 = ha' interrupcao externa armada.
 */
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <optional>
#include <numeric>
#include <string>
#include <string_view>
#include <vector>

#include "chip.hpp"
#include "Stm32Firmware.hpp"
#include "Stm32I2c.hpp"
#include "Stm32Spi.hpp"
#include "Stm32Timer.hpp"
#include "lasecsimul/adapter/UartWire.hpp"
#include "lasecsimul/mcu_abi.h"

namespace {

using namespace lasecsimul::adapter;

constexpr uint32_t kLineCount = kPortCount * 16;
constexpr uint32_t kGpioBytes = 0x400;
constexpr uint32_t kUsartCount = static_cast<uint32_t>(kUsarts.size());
constexpr uint32_t kTimerCount = static_cast<uint32_t>(kTimers.size());
constexpr uint32_t kSpiCount = static_cast<uint32_t>(kSpis.size());
constexpr uint32_t kI2cCount = static_cast<uint32_t>(kI2cs.size());
constexpr uint32_t kNoLine = UINT32_MAX;
constexpr uint64_t kNever = LSDN_QEMU_MODULE_NO_WAKEUP;

// Acima dos registradores do RCC, o que o QEMU conta ao adaptador (hw/arm/stm32f405_simul.c, LASEC_*).
constexpr uint64_t kSocBase = kRccBase + 0xF00;
constexpr uint64_t kSocHclk = 0x00, kSocPclk1 = 0x04, kSocPclk2 = 0x08, kSocReset = 0x0C, kSocExtiArmed = 0x10, kSocPeripheralReset = 0x14,
                   kSocNrst = 0x18;
constexpr uint64_t kSocBytes = 0x20;

// Acima dos registradores de cada timer: as palavras da onda (Stm32Timer.hpp), e onde o QEMU recebe o nivel das entradas.
constexpr uint64_t kTimerWave = 0x200, kTimerInputLevels = 0x300;

// Datasheet, "I/O static characteristics": resistor interno tipico de 40 kohm; a entrada troca perto de VDD/2, com 10 %
// de VDD de histerese.
constexpr double kVdd = 3.3;
constexpr double kPullOhms = 40e3;
constexpr double kRisingVolts = kVdd * 0.55, kFallingVolts = kVdd * 0.45;

enum PinMode : uint32_t { kInput = 0, kOutput = 1, kAlternate = 2, kAnalog = 3 };
enum Pull : uint32_t { kNoPull = 0, kPullUp = 1, kPullDown = 2 };

struct GpioPort {
    uint32_t moder = 0, otyper = 0, pupdr = 0, odr = 0;
    uint64_t afr = 0; // AFRL e AFRH: 4 bits por pino
};

struct Usart : UartWire {
    uint32_t brr = 0, cr1 = 0, cr2 = 0, cr3 = 0;

    bool txOn() const { return (cr1 & (1u << 13)) != 0 && (cr1 & (1u << 3)) != 0; }
    bool rxOn() const { return (cr1 & (1u << 13)) != 0 && (cr1 & (1u << 2)) != 0; }
    bool halfDuplex() const { return (cr3 & (1u << 3)) != 0; }
};

struct Timer {
    stm32::TimerWave wave;
    uint32_t watched = 0; // os canais com algum pino ligado que alguem ve: o CHn ou o CHnN no bit n - 1
    std::array<uint32_t, stm32::kTimerInputs> inputLine; // o pino de cada entrada
    uint32_t inputLevels = 0; // os ultimos que o QEMU recebeu

    Timer() { inputLine.fill(kNoLine); }
};

struct SpiPair { uint32_t clock, data, miso; }; // linhas, ou kNoLine

struct Chip {
    std::array<GpioPort, kPortCount> ports;
    std::array<AlternateFunction, kLineCount> routes{}; // o sinal que a funcao alternativa de cada pino liga agora
    std::array<uint16_t, kPortCount> levels{};          // o nivel logico de cada pad, com a histerese da entrada
    std::array<uint16_t, kLineCount> tenthsMv{};
    std::array<bool, kLineCount> steady{};              // nada de fora muda o nivel do pino (set_pin_steady)
    std::array<uint8_t, kLineCount> feedsBack;          // set_pin_feeds_back: bit 0 chega a este MCU, bit 1 a outro
    std::array<bool, kLineCount> peerReachable{};      // um pino de outro MCU chega a este (set_pin_peer_reachable)
    std::array<bool, kLineCount> uartLinked{};         // o no' do pino so' liga pinos de outros MCUs (set_pin_uart_link)
    // As palavras 14 e 15 do snapshot (ABI 3.12): refeitas so' quando o roteamento, as EXTI ou o circuito mudam -- o
    // snapshot e' pedido a cada evento, e percorrer as linhas por periferico custava ao Core metade do tempo dele. As do
    // snapshot (as escritas, no QEMU) contam so' o que volta a este MCU; quietModules, o que chega a qualquer MCU.
    std::array<uint64_t, 2> quietWords{};
    uint64_t quietModulesAny = 0;
    bool quietStale = true;
    std::array<int32_t, kLineCount> observed;           // quem ve as bordas do pino: ninguem (0), LSDN_PIN_OBSERVED_SAMPLED ou outro
    std::array<Usart, kUsartCount> usarts;
    std::array<Timer, kTimerCount> timers;
    std::array<stm32::Spi, kSpiCount> spis;
    std::array<stm32::I2c, kI2cCount> i2cs;
    std::vector<SpiPair> spiPairs;                      // os escravos que aceitam bytes inteiros (set_spi_byte_pairs)
    // O que cada CHn (0) e CHnN (1) poe no pino agora.
    std::array<std::array<stm32::PadLevel, kTimerCount * 4>, 2> timerLevels{};
    std::deque<LsdnGuestEvent> guestEvents;             // as entradas dos timers, para o QEMU
    uint32_t hclk = kResetClockHz, pclk1 = kResetClockHz, pclk2 = kResetClockHz;
    uint32_t extiArmed = 0;

    Chip() {
        observed.fill(1);
        feedsBack.fill(3);
    }
};

uint32_t modeOf(const Chip& chip, uint32_t line) { return (chip.ports[line / 16].moder >> (2 * (line % 16))) & 3u; }
bool openDrain(const Chip& chip, uint32_t line) { return ((chip.ports[line / 16].otyper >> (line % 16)) & 1u) != 0; }
bool padLevel(const Chip& chip, uint32_t line) { return ((chip.levels[line / 16] >> (line % 16)) & 1u) != 0; }

// O resistor interno: em modo analogico o chip o desliga.
uint32_t pullOf(const Chip& chip, uint32_t line) {
    return modeOf(chip, line) == kAnalog ? uint32_t(kNoPull) : (chip.ports[line / 16].pupdr >> (2 * (line % 16))) & 3u;
}

// ---- USART

/* RM0090 30.3.4: USARTDIV em 1/16 (OVER8 = 0) ou 1/8 (OVER8 = 1, BRR[3] reservado) do relogio do barramento. O bit em ns
 * inteiros, a mesma conta do QEMU (hw/char/stm32f2xx_usart.c): o fim de cada quadro cai no mesmo instante dos dois lados. */
void usartRefreshFormat(Chip& chip, uint32_t index) {
    Usart& u = chip.usarts[index];
    const uint64_t hz = kUsarts[index].bus == Bus::Apb2 ? chip.pclk2 : chip.pclk1;
    const uint64_t units = (u.cr1 & (1u << 15)) != 0 ? ((u.brr >> 4) << 3) | (u.brr & 7u) : u.brr;
    u.bitPeriodNs = hz && units ? std::max<uint64_t>(units * 1'000'000'000ull / hz, 1) : kUartDefaultBitPeriodNs;
    const char* uartMode = std::getenv("LASECSIMUL_LQEMU_UART");
    u.halfPeriodNum = u.halfPeriodDen = 0;
    if (hz && units && uartMode && std::string_view(uartMode) == "rational") {
        const uint64_t numerator = units * (LQ_PS_PER_SECOND / 2);
        const uint64_t divisor = std::gcd(numerator, hz);
        u.halfPeriodNum = numerator / divisor;
        u.halfPeriodDen = hz / divisor;
    }
    u.parityEn = (u.cr1 & (1u << 10)) != 0;
    u.parityOdd = (u.cr1 & (1u << 9)) != 0;
    u.dataBits = static_cast<uint8_t>(((u.cr1 & (1u << 12)) != 0 ? 9u : 8u) - (u.parityEn ? 1u : 0u));
    constexpr uint8_t kStopHalfBits[4] = {2, 1, 4, 3}; // 1, 0,5, 2 e 1,5 bits
    u.stopHalfBits = kStopHalfBits[(u.cr2 >> 12) & 3u];
}

// O pad que o receptor ve: o ligado a ele; em meio duplex, o do proprio TX; kNoLine sem pad.
uint32_t usartRxLine(const Chip& chip, uint32_t index) {
    const SignalKind wanted = chip.usarts[index].halfDuplex() ? SignalKind::UsartTx : SignalKind::UsartRx;
    for (uint32_t line = 0; line < kLineCount; ++line)
        if (chip.routes[line].kind == wanted && chip.routes[line].index == index) return line;
    return kNoLine;
}

// O nivel que o receptor ve agora: o do pad dele; sem pad, a linha em repouso.
bool usartRxPadLevel(const Chip& chip, uint32_t index) {
    const uint32_t line = usartRxLine(chip, index);
    return line == kNoLine || padLevel(chip, line);
}

// Uma borda no pad que o receptor ve.
void usartSampleRx(Chip& chip, uint32_t index, uint64_t nowNs) {
    Usart& u = chip.usarts[index];
    if (u.rxOn()) usartSetRxLevel(u, usartRxPadLevel(chip, index), nowNs);
}

/* O receptor foi ligado, ou passou a ver outro pad: o nivel de agora nao e' uma borda. O chip so' aceita um start bit
 * depois de ver a linha em 1 (RM0090 30.3.3); uma linha solta em 0 nao vira um quadro com erro. */
void usartRewireRx(Chip& chip, uint32_t index) {
    Usart& u = chip.usarts[index];
    if (u.rxPhase == UartRxPhase::Idle) u.rxLevel = u.rxOn() ? usartRxPadLevel(chip, index) : true;
}

// Quem ve o TX: ninguem (os quadros sem bordas); so' outros MCUs, por um fio so' deles (a entrega do byte, fora do meio duplex).
void usartRefreshSilence(Chip& chip, uint32_t index) {
    bool watched = false, linked = false;
    for (uint32_t line = 0; line < kLineCount; ++line) {
        const AlternateFunction& route = chip.routes[line];
        if (route.kind != SignalKind::UsartTx || route.index != index) continue;
        watched = watched || chip.observed[line] != 0;
        linked = linked || chip.uartLinked[line];
    }
    Usart& u = chip.usarts[index];
    u.txSilentFramesAllowed = !watched;
    u.txLinked = linked && !u.halfDuplex();
    if (!u.txLinked) u.txFramesOut.clear();
}

// ---- Timers

// O nivel das entradas que o guest espera. Na primeira vez (o QEMU acabou de pedir) nao e' uma borda: quem decide e' ele.
void timerTellInputs(Chip& chip, uint32_t index, bool always) {
    Timer& t = chip.timers[index];
    if (t.wave.inputs == 0) return;
    uint32_t levels = 0;
    for (uint32_t input = 0; input < stm32::kTimerInputs; ++input)
        if (t.inputLine[input] != kNoLine && padLevel(chip, t.inputLine[input])) levels |= 1u << input;
    if (!always && ((levels ^ t.inputLevels) & t.wave.inputs) == 0) return;
    t.inputLevels = levels;
    chip.guestEvents.push_back({kTimers[index].base + kTimerInputLevels, levels, LSDN_GUEST_EVENT_REGISTER, 0});
}

void timerEvaluate(Chip& chip, uint32_t index, uint64_t nowNs) {
    stm32::TimerWave& wave = chip.timers[index].wave;
    stm32::timerAdvance(wave, nowNs);
    for (uint32_t ch = 0; ch < wave.channels.size(); ++ch)
        for (uint32_t pair = 0; pair < 2; ++pair)
            chip.timerLevels[pair][index * 4 + ch] = stm32::timerOutput(wave, ch, pair != 0, nowNs);
}

// Os pinos de cada timer, depois de uma mudanca nas funcoes alternativas ou em quem observa os pinos.
void timersRewire(Chip& chip) {
    for (Timer& t : chip.timers) {
        t.watched = 0;
        t.inputLine.fill(kNoLine);
    }
    for (const AlternateFunction& f : kAlternateFunctions) {
        const bool channel = f.kind == SignalKind::TimCh || f.kind == SignalKind::TimChN;
        if (!channel && f.kind != SignalKind::TimEtr && f.kind != SignalKind::TimBkin) continue;
        if (modeOf(chip, f.line) != kAlternate || ((chip.ports[f.line / 16].afr >> (4 * (f.line % 16))) & 15u) != f.af) continue;
        Timer& t = chip.timers[channel ? f.index / 4 : f.index];
        if (channel && chip.observed[f.line] != 0) t.watched |= 1u << (f.index % 4);
        if (f.kind != SignalKind::TimChN)
            t.inputLine[channel ? f.index % 4 : f.kind == SignalKind::TimEtr ? uint32_t(stm32::kInputEtr) : uint32_t(stm32::kInputBkin)] = f.line;
    }
    for (uint32_t i = 0; i < kTimerCount; ++i) timerTellInputs(chip, i, false);
}

// ---- SPI

uint32_t pinIndexOf(uint32_t line) {
    for (uint32_t i = 0; i < kPins.size(); ++i)
        if (kPins[i] == line) return i;
    return LSDN_SPI_WIRE_NO_PIN;
}

// Quem precisa das bordas do SPI: ver SpiSilence.
SpiSilence spiSilence(const Chip& chip, uint32_t index, stm32::Spi& spi) {
    uint32_t clock = kNoLine, data = kNoLine, miso = kNoLine, pads = 0, driven = 0;
    bool observed = false, edges = false;
    for (uint32_t line = 0; line < kLineCount; ++line) {
        const AlternateFunction& route = chip.routes[line];
        if (route.index != index) continue;
        if (route.kind == SignalKind::SpiMiso) miso = line;
        if (route.kind != SignalKind::SpiSck && route.kind != SignalKind::SpiMosi) continue;
        if (((chip.extiArmed >> (line % 16)) & 1u) != 0) return SpiSilence::Edges;
        (route.kind == SignalKind::SpiSck ? clock : data) = line;
        ++pads;
        driven += openDrain(chip, line) ? 0u : 1u;
        observed = observed || chip.observed[line] != 0;
        edges = edges || (chip.observed[line] != 0 && chip.observed[line] != LSDN_PIN_OBSERVED_SAMPLED);
    }
    spi.silentClockPin = spi.silentDataPin = LSDN_SPI_WIRE_NO_PIN;
    if (!observed) return SpiSilence::Unobserved;
    // Anunciado, cada sinal por um pino so', que ele dirige de verdade.
    if (pads != (clock != kNoLine ? 1u : 0u) + (data != kNoLine ? 1u : 0u) || driven != pads) return SpiSilence::Edges;
    spi.silentClockPin = pinIndexOf(clock);
    if (!spi.onlyReceives()) spi.silentDataPin = pinIndexOf(data);
    if (!edges) return SpiSilence::Sampled;
    for (const SpiPair& pair : chip.spiPairs)
        if (pair.clock == clock && pair.data == data && (pair.miso == kNoLine || pair.miso == miso)) return SpiSilence::Slaves;
    return SpiSilence::Edges;
}

// Os avisos de um SPI ao QEMU.
void spiDeliver(Chip& chip, uint32_t index) {
    for (auto& events = chip.spis[index].events; !events.empty(); events.pop_front())
        chip.guestEvents.push_back({kSpis[index].base + events.front().offset, events.front().value, LSDN_GUEST_EVENT_REGISTER, 0});
}

void spiPadChanged(Chip& chip, const AlternateFunction& route, bool level, uint64_t nowNs) {
    stm32::Spi& spi = chip.spis[route.index];
    switch (route.kind) {
    case SignalKind::SpiSck: stm32::spiSckInput(spi, level); break;
    case SignalKind::SpiMosi: stm32::spiMosiInput(spi, level, nowNs); break;
    case SignalKind::SpiMiso: stm32::spiMisoInput(spi, level, nowNs); break;
    default: stm32::spiNssInput(spi, level); break;
    }
    spiDeliver(chip, route.index);
}

bool isSpi(SignalKind kind) { return kind >= SignalKind::SpiSck && kind <= SignalKind::SpiNss; }

// Nada de fora muda o que um mestre le: o MISO esta' solto, ou em pino nenhum.
bool spiMisoSteady(const Chip& chip, uint32_t index) {
    for (uint32_t line = 0; line < kLineCount; ++line)
        if (chip.routes[line].kind == SignalKind::SpiMiso && chip.routes[line].index == index && !chip.steady[line]) return false;
    return true;
}

// Depois de uma mudanca nas funcoes dos pinos: o que cada entrada ve agora. Sem pino, 0.
void spisRewire(Chip& chip, uint64_t nowNs) {
    for (uint32_t i = 0; i < kSpiCount; ++i) {
        stm32::Spi& spi = chip.spis[i];
        std::array<bool, 4> levels{};
        for (uint32_t line = 0; line < kLineCount; ++line)
            if (isSpi(chip.routes[line].kind) && chip.routes[line].index == i)
                levels[static_cast<size_t>(chip.routes[line].kind) - static_cast<size_t>(SignalKind::SpiSck)] = padLevel(chip, line);
        spi.slave.sck = levels[0]; // nao e' uma borda
        stm32::spiMisoInput(spi, levels[1], nowNs);
        stm32::spiMosiInput(spi, levels[2], nowNs);
        stm32::spiNssInput(spi, levels[3]);
        spi.silence = spiSilence(chip, i, spi);
        spi.misoSteady = spiMisoSteady(chip, i);
        spiDeliver(chip, i);
    }
}
/* O que o QEMU precisa saber para nao esperar a resposta de cada quadro (hw/arm/stm32f405_simul.c, SPI_FORECAST_*). Bit 0: um
 * mestre le sempre o nivel do bit 1, porque nada pode responder no MISO (sem pino, o nivel em que ele ficou). Bit 2: e ninguem
 * olha as linhas, ou so' escravos que tomam bytes inteiros (nos modos 0 e 3): os quadros podem vir juntos. */
uint64_t spiGuestForecast(const stm32::Spi& spi) {
    if (!spi.misoSteady) return 0;
    const bool together = spi.silence == SpiSilence::Unobserved || (spi.silence == SpiSilence::Slaves && spi.on(0) == spi.on(1));
    return 1u | (spi.misoInput ? 2u : 0u) | (together ? 4u : 0u);
}

void spisRefreshSilence(Chip& chip) {
    for (uint32_t i = 0; i < kSpiCount; ++i) {
        chip.spis[i].silence = spiSilence(chip, i, chip.spis[i]);
        chip.spis[i].misoSteady = spiMisoSteady(chip, i);
    }
}

// ---- I2C

bool isI2c(SignalKind kind) { return kind == SignalKind::I2cScl || kind == SignalKind::I2cSda; }

void i2cDeliver(Chip& chip, uint32_t index) {
    stm32::I2c& i2c = chip.i2cs[index];
    while (!i2c.sEvents.empty())
        chip.guestEvents.push_back({kI2cs[index].base + stm32::kI2cHeard, stm32::i2cTakeEvent(i2c), LSDN_GUEST_EVENT_REGISTER, 0});
}

void i2cRewire(Chip& chip, uint32_t index, uint64_t nowNs) {
    bool scl = true, sda = true; // uma linha sem pino esta' em alto
    for (uint32_t line = 0; line < kLineCount; ++line) {
        if (!isI2c(chip.routes[line].kind) || chip.routes[line].index != index) continue;
        (chip.routes[line].kind == SignalKind::I2cScl ? scl : sda) = padLevel(chip, line);
    }
    stm32::i2cRouteInputs(chip.i2cs[index], scl, sda, nowNs);
}

// ---- GPIO

void routePort(Chip& chip, uint32_t port, uint64_t nowNs) {
    for (uint32_t pin = 0; pin < 16; ++pin) {
        const uint32_t line = port * 16 + pin;
        AlternateFunction route{};
        if (modeOf(chip, line) == kAlternate) {
            const uint8_t af = static_cast<uint8_t>((chip.ports[port].afr >> (4 * pin)) & 15u);
            for (const AlternateFunction& f : kAlternateFunctions)
                if (f.line == line && f.af == af) route = f;
        }
        chip.routes[line] = route;
    }
    chip.quietStale = true;
    for (uint32_t i = 0; i < kUsartCount; ++i) {
        usartRewireRx(chip, i);
        usartRefreshSilence(chip, i);
    }
    timersRewire(chip);
    spisRewire(chip, nowNs);
    for (uint32_t i = 0; i < kI2cCount; ++i) i2cRewire(chip, i, nowNs);
}

using stm32::PadLevel;

PadLevel padDrive(const Chip& chip, uint32_t line) {
    PadLevel drive;
    switch (modeOf(chip, line)) {
    case kOutput:
        drive = {true, ((chip.ports[line / 16].odr >> (line % 16)) & 1u) != 0};
        break;
    case kAlternate: {
        const AlternateFunction& route = chip.routes[line];
        if (route.kind == SignalKind::TimCh || route.kind == SignalKind::TimChN) {
            drive = chip.timerLevels[route.kind == SignalKind::TimChN][route.index];
            break;
        }
        if (isSpi(route.kind)) {
            const stm32::Spi& spi = chip.spis[route.index];
            drive = route.kind == SignalKind::SpiSck    ? spi.sckPad()
                    : route.kind == SignalKind::SpiMosi ? spi.mosiPad()
                    : route.kind == SignalKind::SpiMiso ? spi.misoPad()
                                                        : spi.nssPad();
            break;
        }
        if (isI2c(route.kind)) {
            const stm32::I2c& i2c = chip.i2cs[route.index];
            const bool scl = route.kind == SignalKind::I2cScl;
            // Solta, a linha e' um 1: num pino que nao esta' em dreno aberto ele sai.
            drive = {i2c.enabled, !(scl ? i2c.sclOutputEnabled : i2c.sdaOutputEnabled) || (scl ? i2c.sclOutputLevel : i2c.sdaOutputLevel)};
            break;
        }
        if (route.kind != SignalKind::UsartTx) return drive;
        const Usart& u = chip.usarts[route.index];
        if (!u.txOn() || (u.halfDuplex() && !u.txActive)) return drive; // o transmissor solta o pino
        drive = {true, u.txLevel};
        break;
    }
    default:
        return drive;
    }
    if (openDrain(chip, line) && drive.high) drive.enabled = false;
    return drive;
}

struct GpioModule { Chip* chip; };
struct SocModule { Chip* chip; };
struct UsartModule { Chip* chip; uint32_t index; };
struct TimerModule { Chip* chip; uint32_t index; };
struct SpiModule { Chip* chip; uint32_t index; };
struct I2cModule { Chip* chip; uint32_t index; };

template <class T> T& as(LsdnQemuModule* module) { return *reinterpret_cast<T*>(module); }
template <class T> void destroyModule(LsdnQemuModule* module) { delete reinterpret_cast<T*>(module); }

void gpioWriteAt(LsdnQemuModule* module, uint64_t address, uint64_t value, uint64_t nowNs) {
    Chip& chip = *as<GpioModule>(module).chip;
    const uint64_t offset = address - kGpioBase;
    const uint32_t port = static_cast<uint32_t>(offset / kGpioBytes), data = static_cast<uint32_t>(value);
    if (port >= kPortCount) return;
    GpioPort& p = chip.ports[port];
    switch (offset % kGpioBytes) {
    case 0x00: p.moder = data; break;
    case 0x04: p.otyper = data; spisRefreshSilence(chip); return;
    case 0x0C: p.pupdr = data; return;
    case 0x14: p.odr = data; return;
    case 0x20: p.afr = (p.afr & 0xFFFFFFFF00000000ull) | data; break;
    case 0x24: p.afr = (p.afr & 0xFFFFFFFFull) | static_cast<uint64_t>(data) << 32; break;
    default: return;
    }
    routePort(chip, port, nowNs);
}
void gpioWrite(LsdnQemuModule* module, uint64_t address, uint64_t value) { gpioWriteAt(module, address, value, 0); }
uint64_t readNothing(LsdnQemuModule*, uint64_t) { return 0; } // quem responde ao guest e' o QEMU

int32_t gpioOutputEnabled(LsdnQemuModule* module, uint32_t line) {
    return line < kLineCount && padDrive(*as<GpioModule>(module).chip, line).enabled;
}
int32_t gpioOutputLevel(LsdnQemuModule* module, uint32_t line) {
    return line < kLineCount && padDrive(*as<GpioModule>(module).chip, line).high;
}

void gpioSetVoltageAt(LsdnQemuModule* module, uint32_t line, double volts, uint64_t nowNs) {
    Chip& chip = *as<GpioModule>(module).chip;
    if (line >= kLineCount) return;
    chip.tenthsMv[line] = static_cast<uint16_t>(std::lround(std::clamp(volts, 0.0, 6.5535) * 10000.0));
    const uint16_t bit = static_cast<uint16_t>(1u << (line % 16));
    uint16_t& levels = chip.levels[line / 16];
    const bool was = (levels & bit) != 0, high = volts > (was ? kFallingVolts : kRisingVolts);
    if (was == high) return;
    levels = static_cast<uint16_t>(high ? levels | bit : levels & ~bit);
    const AlternateFunction& route = chip.routes[line];
    if (route.kind == SignalKind::UsartRx || (route.kind == SignalKind::UsartTx && chip.usarts[route.index].halfDuplex()))
        usartSampleRx(chip, route.index, nowNs);
    if (isSpi(route.kind)) spiPadChanged(chip, route, high, nowNs);
    if (isI2c(route.kind)) {
        i2cInputAt(chip.i2cs[route.index], route.index, route.kind == SignalKind::I2cScl, high, nowNs);
        i2cDeliver(chip, route.index);
    }
    for (uint32_t i = 0; i < kTimerCount; ++i)
        if (chip.timers[i].wave.inputs != 0) timerTellInputs(chip, i, false);
}
void gpioSetVoltagesAt(LsdnQemuModule* module, const uint32_t* lines, const double* volts, uint32_t count, uint64_t nowNs) {
    for (uint32_t i = 0; i < count; ++i) gpioSetVoltageAt(module, lines[i], volts[i], nowNs);
}
void gpioSetLevelAt(LsdnQemuModule* module, uint32_t line, int32_t level, uint64_t nowNs) {
    gpioSetVoltageAt(module, line, level ? kVdd : 0.0, nowNs);
}
void gpioSetLevel(LsdnQemuModule* module, uint32_t line, int32_t level) { gpioSetLevelAt(module, line, level, 0); }

int32_t gpioPullState(LsdnQemuModule* module, uint32_t line) {
    if (line >= kLineCount) return 0;
    const uint32_t pull = pullOf(*as<GpioModule>(module).chip, line);
    return pull == kPullUp ? LSDN_PULL_UP : pull == kPullDown ? LSDN_PULL_DOWN : LSDN_PULL_NONE;
}
// O resistor interno com o valor do chip: a fonte (VDD ou 0 V) atras de 40 kohm. O resistor generico do Core e' mais fraco.
int32_t gpioPinAnalog(LsdnQemuModule* module, uint32_t line, double* volts, double* ohms) {
    if (line >= kLineCount) return 0;
    const Chip& chip = *as<GpioModule>(module).chip;
    const uint32_t pull = pullOf(chip, line);
    if (padDrive(chip, line).enabled || (pull != kPullUp && pull != kPullDown)) return 0;
    *volts = pull == kPullUp ? kVdd : 0.0;
    *ohms = kPullOhms;
    return 1;
}
void gpioPinStates(LsdnQemuModule* module, const uint32_t* lines, uint32_t count, uint8_t* out) {
    const Chip& chip = *as<GpioModule>(module).chip;
    for (uint32_t i = 0; i < count; ++i) {
        out[i] = 0;
        if (lines[i] >= kLineCount) continue;
        const PadLevel drive = padDrive(chip, lines[i]);
        const uint32_t pull = pullOf(chip, lines[i]);
        if (drive.enabled)
            out[i] = static_cast<uint8_t>(LSDN_PIN_STATE_OUTPUT_ENABLED | (drive.high ? LSDN_PIN_STATE_OUTPUT_HIGH : 0u));
        else if (pull == kPullUp || pull == kPullDown)
            out[i] = static_cast<uint8_t>(LSDN_PIN_STATE_ANALOG);
    }
}
uint32_t gpioUartTxOnLine(LsdnQemuModule* module, uint32_t line) {
    const Chip& chip = *as<GpioModule>(module).chip;
    return line < kLineCount && chip.routes[line].kind == SignalKind::UsartTx ? chip.routes[line].index + 1u : 0u;
}

const LsdnQemuModuleVTable kGpioVTable = [] {
    LsdnQemuModuleVTable v{};
    v.write_register = gpioWrite;
    v.read_register = readNothing;
    v.is_output_enabled = gpioOutputEnabled;
    v.output_level = gpioOutputLevel;
    v.set_input_level = gpioSetLevel;
    v.destroy = destroyModule<GpioModule>;
    v.write_register_at = gpioWriteAt;
    v.set_input_level_at = gpioSetLevelAt;
    v.set_input_voltage_at = gpioSetVoltageAt;
    v.get_pull_state = gpioPullState;
    v.get_pin_states = gpioPinStates;
    v.set_input_voltages_at = gpioSetVoltagesAt;
    v.uart_tx_on_line = gpioUartTxOnLine;
    v.get_pin_analog = gpioPinAnalog;
    return v;
}();

// ---- USART, o modulo

Usart& usartOf(LsdnQemuModule* module) { return as<UsartModule>(module).chip->usarts[as<UsartModule>(module).index]; }

void usartWriteAt(LsdnQemuModule* module, uint64_t address, uint64_t value, uint64_t nowNs) {
    Chip& chip = *as<UsartModule>(module).chip;
    const uint32_t index = as<UsartModule>(module).index, data = static_cast<uint32_t>(value);
    Usart& u = chip.usarts[index];
    const uint64_t offset = address - kUsarts[index].base;
    if (offset != 0x04) usartSampleRxUntil(u, nowNs); // os bits que ja' passaram, no formato de ate' agora
    switch (offset) {
    case 0x04: // DR: comeca agora, ou espera no TDR -- que guarda um dado so', e o novo toma o lugar do que esperava
        if (!u.txFifo.empty()) u.txFifo.back() = static_cast<uint16_t>(data & 0x1FFu);
        else u.txFifo.push_back(static_cast<uint16_t>(data & 0x1FFu));
        if (u.txOn()) usartStartTx(u, nowNs);
        return;
    case 0x08: u.brr = data; break;
    case 0x0C: {
        const bool wasOn = u.txOn();
        u.cr1 = data;
        usartRefreshFormat(chip, index);
        usartSampleRxUntil(u, nowNs);
        if (!wasOn && u.txOn()) usartStartIdle(u, nowNs); // RM0090 30.3.2: um quadro em repouso antes do primeiro dado
        usartRewireRx(chip, index);
        return;
    }
    case 0x10: u.cr2 = data; break;
    case 0x14:
        u.cr3 = data;
        usartRewireRx(chip, index);
        usartRefreshSilence(chip, index);
        break;
    default: return;
    }
    usartRefreshFormat(chip, index);
    usartSampleRxUntil(u, nowNs);
}
void usartWrite(LsdnQemuModule* module, uint64_t address, uint64_t value) { usartWriteAt(module, address, value, 0); }

uint64_t usartWakeupAt(LsdnQemuModule* module, uint64_t nowNs) { return nextUsartWakeupDelayNs(usartOf(module), nowNs); }
uint64_t usartWakeup(LsdnQemuModule* module) { return usartWakeupAt(module, 0); }
void usartOnWakeup(LsdnQemuModule* module, uint64_t nowNs) { usartAdvanceDueWork(usartOf(module), nowNs); }

int32_t popByte(std::deque<uint8_t>& queue, uint8_t* out) {
    if (queue.empty() || !out) return 0;
    *out = queue.front();
    queue.pop_front();
    return 1;
}
int32_t usartDrainMonitor(LsdnQemuModule* module, int32_t tx, uint8_t* out) {
    return popByte(tx ? usartOf(module).txMonitor : usartOf(module).rxMonitor, out);
}
uint32_t usartMonitorDropped(LsdnQemuModule* module, int32_t tx) {
    return tx ? usartOf(module).txMonitorDropped : usartOf(module).rxMonitorDropped;
}
size_t usartInject(LsdnQemuModule* module, const uint8_t* bytes, size_t count) {
    return bytes ? usartQueuePacedRx(usartOf(module), bytes, count) : 0;
}
int32_t usartDrainWireTap(LsdnQemuModule* module, uint8_t* out) { return popByte(usartOf(module).txWireTap, out); }

const LsdnQemuModuleVTable kUsartVTable = [] {
    LsdnQemuModuleVTable v{};
    v.write_register = usartWrite;
    v.read_register = readNothing;
    v.destroy = destroyModule<UsartModule>;
    v.next_wakeup_delay_ns = usartWakeup;
    v.on_wakeup = usartOnWakeup;
    v.write_register_at = usartWriteAt;
    v.next_wakeup_delay_ns_at = usartWakeupAt;
    v.drain_monitor_byte = usartDrainMonitor;
    v.monitor_dropped_count = usartMonitorDropped;
    v.inject_rx_bytes = usartInject;
    v.drain_wire_tap_byte = usartDrainWireTap;
    return v;
}();

// ---- Timer, o modulo

void timerWriteAt(LsdnQemuModule* module, uint64_t address, uint64_t value, uint64_t nowNs) {
    Chip& chip = *as<TimerModule>(module).chip;
    const uint32_t index = as<TimerModule>(module).index;
    const uint64_t offset = address - kTimers[index].base - kTimerWave;
    if (offset >= 8 * stm32::kTimerWords || !stm32::timerWrite(chip.timers[index].wave, static_cast<uint32_t>(offset / 8), value, nowNs)) return;
    timerEvaluate(chip, index, nowNs);
    if (offset / 8 == stm32::kInputsWord) timerTellInputs(chip, index, true);
}
void timerWrite(LsdnQemuModule* module, uint64_t address, uint64_t value) { timerWriteAt(module, address, value, 0); }

uint64_t timerWakeupAt(LsdnQemuModule* module, uint64_t nowNs) {
    const Timer& t = as<TimerModule>(module).chip->timers[as<TimerModule>(module).index];
    return delayUntilNs(stm32::timerNextEdgeNs(t.wave, t.watched, nowNs), nowNs);
}
uint64_t timerWakeup(LsdnQemuModule* module) { return timerWakeupAt(module, 0); }
void timerOnWakeup(LsdnQemuModule* module, uint64_t nowNs) {
    timerEvaluate(*as<TimerModule>(module).chip, as<TimerModule>(module).index, nowNs);
}

const LsdnQemuModuleVTable kTimerVTable = [] {
    LsdnQemuModuleVTable v{};
    v.write_register = timerWrite;
    v.read_register = readNothing;
    v.destroy = destroyModule<TimerModule>;
    v.next_wakeup_delay_ns = timerWakeup;
    v.on_wakeup = timerOnWakeup;
    v.write_register_at = timerWriteAt;
    v.next_wakeup_delay_ns_at = timerWakeupAt;
    return v;
}();

// ---- SPI, o modulo

stm32::Spi& spiOf(LsdnQemuModule* module) { return as<SpiModule>(module).chip->spis[as<SpiModule>(module).index]; }

void spiWriteAt(LsdnQemuModule* module, uint64_t address, uint64_t value, uint64_t nowNs) {
    Chip& chip = *as<SpiModule>(module).chip;
    const uint32_t index = as<SpiModule>(module).index;
    stm32::Spi& spi = chip.spis[index];
    const uint64_t offset = address - kSpis[index].base;
    if (offset == LSDN_SPI_CORE_MISO_BYTE) {
        spiAnswerSilentByte(spi, value);
        return;
    }
    if (offset < stm32::kSpiTell) return;
    const uint32_t mode = spi.mode;
    stm32::spiTold(spi, static_cast<uint32_t>((offset - stm32::kSpiTell) / 4), static_cast<uint32_t>(value), nowNs);
    if (spi.mode != mode) spi.silence = spiSilence(chip, index, spi);
    spiDeliver(chip, index);
}
void spiWrite(LsdnQemuModule* module, uint64_t address, uint64_t value) { spiWriteAt(module, address, value, 0); }

uint64_t spiWakeupAt(LsdnQemuModule* module, uint64_t nowNs) { return delayUntilNs(spiOf(module).dueNs, nowNs); }
uint64_t spiWakeup(LsdnQemuModule* module) { return spiWakeupAt(module, 0); }
void spiOnWakeup(LsdnQemuModule* module, uint64_t nowNs) {
    stm32::spiRun(spiOf(module), nowNs);
    spiDeliver(*as<SpiModule>(module).chip, as<SpiModule>(module).index);
}
uint32_t spiDrainBytes(LsdnQemuModule* module, LsdnSpiWireByte* out, uint32_t cap) { return out ? spiDrainTap(spiOf(module), out, cap) : 0; }

const LsdnQemuModuleVTable kSpiVTable = [] {
    LsdnQemuModuleVTable v{};
    v.write_register = spiWrite;
    v.read_register = readNothing;
    v.destroy = destroyModule<SpiModule>;
    v.next_wakeup_delay_ns = spiWakeup;
    v.on_wakeup = spiOnWakeup;
    v.write_register_at = spiWriteAt;
    v.next_wakeup_delay_ns_at = spiWakeupAt;
    v.drain_spi_bytes = spiDrainBytes;
    return v;
}();

// ---- I2C, o modulo

stm32::I2c& i2cOf(LsdnQemuModule* module) { return as<I2cModule>(module).chip->i2cs[as<I2cModule>(module).index]; }

void i2cWriteAt(LsdnQemuModule* module, uint64_t address, uint64_t value, uint64_t nowNs) {
    stm32::I2c& i2c = i2cOf(module);
    const uint32_t index = as<I2cModule>(module).index;
    const uint64_t offset = address - kI2cs[index].base;
    if (i2cCoreWrite(i2c, offset, value, nowNs)) return;
    if (offset >= stm32::kI2cTell && offset < stm32::kI2cTell + 4 * stm32::kI2cTells)
        stm32::i2cTold(i2c, static_cast<uint32_t>((offset - stm32::kI2cTell) / 4), static_cast<uint32_t>(value), nowNs);
    i2cDeliver(*as<I2cModule>(module).chip, index);
}
void i2cWrite(LsdnQemuModule* module, uint64_t address, uint64_t value) { i2cWriteAt(module, address, value, 0); }
uint64_t i2cRead(LsdnQemuModule* module, uint64_t address) {
    uint64_t value = 0;
    i2cCoreRead(i2cOf(module), address - kI2cs[as<I2cModule>(module).index].base, value);
    return value;
}
uint64_t i2cWakeupAt(LsdnQemuModule* module, uint64_t nowNs) { return delayUntilNs(i2cNextDueNs(i2cOf(module)), nowNs); }
uint64_t i2cWakeupDelay(LsdnQemuModule* module) { return i2cWakeupAt(module, 0); }
void i2cOnWakeup(LsdnQemuModule* module, uint64_t nowNs) {
    i2cWakeup(i2cOf(module), nowNs);
    i2cDeliver(*as<I2cModule>(module).chip, as<I2cModule>(module).index);
}

const LsdnQemuModuleVTable kI2cVTable = [] {
    LsdnQemuModuleVTable v{};
    v.write_register = i2cWrite;
    v.read_register = i2cRead;
    v.destroy = destroyModule<I2cModule>;
    v.next_wakeup_delay_ns = i2cWakeupDelay;
    v.on_wakeup = i2cOnWakeup;
    v.write_register_at = i2cWriteAt;
    v.next_wakeup_delay_ns_at = i2cWakeupAt;
    return v;
}();

// ---- O chip: relogios, reset, EXTI

void refreshSerialClocks(Chip& chip) {
    for (uint32_t i = 0; i < kUsartCount; ++i) usartRefreshFormat(chip, i);
    for (uint32_t i = 0; i < kSpiCount; ++i) stm32::spiRefreshClock(chip.spis[i], kSpis[i].bus == Bus::Apb2 ? chip.pclk2 : chip.pclk1);
}

void portReset(Chip& chip, uint32_t port) {
    chip.ports[port] = GpioPort{};
    chip.ports[port].moder = kModerReset[port];
    chip.ports[port].pupdr = kPupdrReset[port];
}

// O que o usuario le nos monitores nao e' do chip: fica.
void usartReset(Usart& u) {
    Usart fresh;
    fresh.txMonitor.swap(u.txMonitor);
    fresh.rxMonitor.swap(u.rxMonitor);
    fresh.txWireTap.swap(u.txWireTap);
    fresh.txMonitorDropped = u.txMonitorDropped;
    fresh.rxMonitorDropped = u.rxMonitorDropped;
    fresh.txWireTapDropped = u.txWireTapDropped;
    u = std::move(fresh);
}

// Um bit de RCC_xxxRSTR: so' o periferico em `base`.
void peripheralReset(Chip& chip, uint64_t base, uint64_t nowNs) {
    for (uint32_t port = 0; port < kPortCount; ++port) {
        if (base != kGpioBase + port * kGpioBytes) continue;
        portReset(chip, port);
        routePort(chip, port, nowNs);
    }
    for (uint32_t i = 0; i < kUsartCount; ++i) {
        if (base != kUsarts[i].base) continue;
        usartReset(chip.usarts[i]);
        usartRefreshFormat(chip, i);
        usartRewireRx(chip, i);
        usartRefreshSilence(chip, i);
    }
    for (uint32_t i = 0; i < kSpiCount; ++i) {
        if (base != kSpis[i].base) continue;
        chip.spis[i] = {};
        refreshSerialClocks(chip);
        spisRewire(chip, nowNs);
    }
    for (uint32_t i = 0; i < kI2cCount; ++i) {
        if (base != kI2cs[i].base) continue;
        chip.i2cs[i] = {};
        i2cRewire(chip, i, nowNs);
    }
}

void chipReset(Chip& chip, uint64_t nowNs) {
    // Os niveis dos pads nao sao do chip: ficam.
    for (uint32_t port = 0; port < kPortCount; ++port) portReset(chip, port);
    chip.hclk = chip.pclk1 = chip.pclk2 = kResetClockHz;
    chip.extiArmed = 0;
    chip.quietStale = true;
    for (Usart& u : chip.usarts) usartReset(u);
    chip.guestEvents.clear();
    for (uint32_t i = 0; i < kTimerCount; ++i) {
        stm32::TimerWave& wave = chip.timers[i].wave;
        wave = {};
        wave.counterMask = wave.arr = kTimers[i].counterBits == 32 ? UINT32_MAX : 0xFFFFu;
        for (auto& levels : chip.timerLevels) std::fill_n(levels.begin() + i * 4, 4, stm32::PadLevel{});
    }
    chip.spis = {};
    chip.i2cs = {};
    refreshSerialClocks(chip);
    for (uint32_t port = 0; port < kPortCount; ++port) routePort(chip, port, nowNs);
}

void socWriteAt(LsdnQemuModule* module, uint64_t address, uint64_t value, uint64_t nowNs) {
    Chip& chip = *as<SocModule>(module).chip;
    switch (address - kSocBase) {
    case kSocHclk: chip.hclk = static_cast<uint32_t>(value); return;
    case kSocPclk1: chip.pclk1 = static_cast<uint32_t>(value); break;
    case kSocPclk2: chip.pclk2 = static_cast<uint32_t>(value); break;
    case kSocReset: chipReset(chip, nowNs); return;
    case kSocPeripheralReset: peripheralReset(chip, value, nowNs); return;
    case kSocExtiArmed:
        chip.extiArmed = static_cast<uint32_t>(value);
        chip.quietStale = true;
        spisRefreshSilence(chip);
        return;
    default: return;
    }
    refreshSerialClocks(chip);
}
void socWrite(LsdnQemuModule* module, uint64_t address, uint64_t value) { socWriteAt(module, address, value, 0); }
void socReset(LsdnQemuModule* module) { chipReset(*as<SocModule>(module).chip, 0); }

const LsdnQemuModuleVTable kSocVTable = [] {
    LsdnQemuModuleVTable v{};
    v.reset = socReset;
    v.write_register = socWrite;
    v.read_register = readNothing;
    v.destroy = destroyModule<SocModule>;
    v.write_register_at = socWriteAt;
    return v;
}();

// ---- O plugin

struct Adapter {
    Chip chip;
    std::vector<std::string> pinIds;
    std::vector<LsdnPinMapping> pins;
    std::vector<std::string> args;
    std::vector<const char*> argv;
    std::string firmwareProblem;
};
Adapter& adapterOf(LsdnMcuAdapter* adapter) { return *reinterpret_cast<Adapter*>(adapter); }

// A ordem de createModules().
constexpr uint32_t kFirstUsartModule = 2, kFirstTimerModule = kFirstUsartModule + kUsartCount,
                   kFirstSpiModule = kFirstTimerModule + kTimerCount, kFirstI2cModule = kFirstSpiModule + kSpiCount,
                   kModuleCount = kFirstI2cModule + kI2cCount;

LsdnMcuAdapter* create(void*, const LsdnMcuHostApi*) {
    auto* state = new Adapter();
    chipReset(state->chip, 0);
    state->pinIds.reserve(kPins.size() + 1);
    for (uint8_t line : kPins) {
        state->pinIds.push_back(std::string("P") + static_cast<char>('A' + line / 16) + std::to_string(line % 16));
        state->pins.push_back(LsdnPinMapping{state->pinIds.back().c_str(), LSDN_MODULE_GPIO, 0, line});
    }
    state->pinIds.push_back("NRST");
    state->pins.push_back(LsdnPinMapping{state->pinIds.back().c_str(), LSDN_MODULE_RESET, 0, 0});
    return reinterpret_cast<LsdnMcuAdapter*>(state);
}
void destroy(LsdnMcuAdapter* adapter) { delete &adapterOf(adapter); }

LsdnQemuLaunchSpec buildLaunchArgs(LsdnMcuAdapter* adapter, const char* firmwarePath) {
    Adapter& state = adapterOf(adapter);
    const std::string path = firmwarePath ? firmwarePath : "";
    state.args = {"qemu-system-arm", "-M", kQemuMachine, "-nodefaults", "-display", "none"};
    if (stm32ImageKind(path) == Stm32Image::Hex) {
        std::string escaped; // uma virgula no caminho separaria opcoes
        for (char c : path) {
            escaped += c;
            if (c == ',') escaped += c;
        }
        state.args.insert(state.args.end(), {"-device", "loader,file=" + escaped});
    } else {
        state.args.insert(state.args.end(), {"-kernel", path}); // o .elf nos enderecos dele; o .bin no comeco da flash
    }
    // O relogio contado por instrucao, base do lockstep com o Core. O tempo de cada instrucao segue o HCLK que o programa
    // configurar (updtCpuFreqHz, no QEMU); o shift e' so' o valor inicial.
    state.args.insert(state.args.end(), {"-accel", "tcg,thread=single", "-icount", "shift=4,align=off,sleep=off"});
    state.argv.clear();
    for (const std::string& arg : state.args) state.argv.push_back(arg.c_str());
    return LsdnQemuLaunchSpec{"qemu-system-arm", state.argv.data(), static_cast<uint32_t>(state.argv.size())};
}

uint32_t memoryRegions(LsdnMcuAdapter*, LsdnMemoryRegion* out, uint32_t cap) {
    if (out && cap >= kModuleCount) {
        out[0] = {kGpioBase, kGpioBase + kPortCount * kGpioBytes - 1, LSDN_MODULE_GPIO, 0};
        out[1] = {kSocBase, kSocBase + kSocBytes - 1, LSDN_MODULE_TIMER, 0};
        for (uint32_t i = 0; i < kUsartCount; ++i)
            out[kFirstUsartModule + i] = {kUsarts[i].base, kUsarts[i].base + 0x3FF, LSDN_MODULE_USART, i};
        for (uint32_t i = 0; i < kTimerCount; ++i)
            out[kFirstTimerModule + i] = {kTimers[i].base, kTimers[i].base + 0x3FF, LSDN_MODULE_PWM, i};
        for (uint32_t i = 0; i < kSpiCount; ++i)
            out[kFirstSpiModule + i] = {kSpis[i].base, kSpis[i].base + 0x3FF, LSDN_MODULE_SPI, i};
        for (uint32_t i = 0; i < kI2cCount; ++i)
            out[kFirstI2cModule + i] = {kI2cs[i].base, kI2cs[i].base + 0x3FF, LSDN_MODULE_I2C, i};
    }
    return kModuleCount;
}

uint32_t pinMap(LsdnMcuAdapter* adapter, LsdnPinMapping* out, uint32_t cap) {
    const std::vector<LsdnPinMapping>& pins = adapterOf(adapter).pins;
    if (out && cap >= pins.size()) std::copy(pins.begin(), pins.end(), out);
    return static_cast<uint32_t>(pins.size());
}

uint32_t createModules(LsdnMcuAdapter* adapter, LsdnQemuModuleHandle* out, uint32_t cap) {
    if (!out || cap < kModuleCount) return kModuleCount;
    Chip* chip = &adapterOf(adapter).chip;
    const auto handle = [](auto* module) { return reinterpret_cast<LsdnQemuModule*>(module); };
    out[0] = {LSDN_MODULE_GPIO, 0, handle(new GpioModule{chip}), &kGpioVTable};
    out[1] = {LSDN_MODULE_TIMER, 0, handle(new SocModule{chip}), &kSocVTable};
    for (uint32_t i = 0; i < kUsartCount; ++i)
        out[kFirstUsartModule + i] = {LSDN_MODULE_USART, i, handle(new UsartModule{chip, i}), &kUsartVTable};
    for (uint32_t i = 0; i < kTimerCount; ++i)
        out[kFirstTimerModule + i] = {LSDN_MODULE_PWM, i, handle(new TimerModule{chip, i}), &kTimerVTable};
    for (uint32_t i = 0; i < kSpiCount; ++i)
        out[kFirstSpiModule + i] = {LSDN_MODULE_SPI, i, handle(new SpiModule{chip, i}), &kSpiVTable};
    for (uint32_t i = 0; i < kI2cCount; ++i)
        out[kFirstI2cModule + i] = {LSDN_MODULE_I2C, i, handle(new I2cModule{chip, i}), &kI2cVTable};
    return kModuleCount;
}

void setPinObserved(LsdnMcuAdapter* adapter, uint32_t pin, int32_t observed) {
    if (pin >= kPins.size()) return;
    Chip& chip = adapterOf(adapter).chip;
    chip.observed[kPins[pin]] = observed;
    for (uint32_t i = 0; i < kUsartCount; ++i) usartRefreshSilence(chip, i);
    timersRewire(chip);
    spisRefreshSilence(chip);
}

void setPinSteady(LsdnMcuAdapter* adapter, uint32_t pin, int32_t steady) {
    if (pin >= kPins.size()) return;
    Chip& chip = adapterOf(adapter).chip;
    chip.steady[kPins[pin]] = steady != 0;
    spisRefreshSilence(chip);
}

void setPinFeedsBack(LsdnMcuAdapter* adapter, uint32_t pin, int32_t feedsBack) {
    if (pin >= kPins.size()) return;
    Chip& chip = adapterOf(adapter).chip;
    chip.feedsBack[kPins[pin]] = static_cast<uint8_t>(feedsBack & 3);
    chip.quietStale = true;
}

void refreshQuietWords(Chip& chip);

// ABI 3.12: o despertar de uma USART so' move o TX (o RX recebendo ja' o faz rigido) e o de um timer, os canais
uint32_t quietModules(LsdnMcuAdapter* adapter, uint8_t* out, uint32_t count) {
    if (!out || count < kModuleCount) return 0;
    Chip& chip = adapterOf(adapter).chip;
    if (chip.quietStale) refreshQuietWords(chip);
    std::fill_n(out, kModuleCount, uint8_t{0});
    for (uint32_t i = 0; i < kUsartCount; ++i) out[kFirstUsartModule + i] = (chip.quietModulesAny >> i) & 1u;
    for (uint32_t i = 0; i < kTimerCount; ++i) out[kFirstTimerModule + i] = (chip.quietModulesAny >> (16 + i)) & 1u;
    return kModuleCount;
}

void setPinPeerReachable(LsdnMcuAdapter* adapter, uint32_t pin, int32_t reachable) {
    if (pin >= kPins.size()) return;
    adapterOf(adapter).chip.peerReachable[kPins[pin]] = reachable != 0;
}

// ---- A entrega do byte (ABI 3.13, docs/85)

void setPinUartLink(LsdnMcuAdapter* adapter, uint32_t pin, int32_t linked) {
    if (pin >= kPins.size()) return;
    Chip& chip = adapterOf(adapter).chip;
    chip.uartLinked[kPins[pin]] = linked != 0;
    for (uint32_t i = 0; i < kUsartCount; ++i) usartRefreshSilence(chip, i);
}

// Cada quadro sai por cada pino ligado que leva o TX dele.
uint32_t drainUartFrames(LsdnMcuAdapter* adapter, LsdnUartFrame* out, uint32_t cap) {
    if (!out) return 0;
    Chip& chip = adapterOf(adapter).chip;
    uint32_t count = 0;
    for (uint32_t i = 0; i < kUsartCount; ++i) {
        std::deque<UartFrameOut>& frames = chip.usarts[i].txFramesOut;
        for (; !frames.empty(); frames.pop_front()) {
            uint32_t pins = 0;
            for (uint32_t pin = 0; pin < kPins.size(); ++pin) {
                const AlternateFunction& route = chip.routes[kPins[pin]];
                pins += route.kind == SignalKind::UsartTx && route.index == i && chip.uartLinked[kPins[pin]] ? 1u : 0u;
            }
            if (count + pins > cap) return count;
            const UartFrameOut& f = frames.front();
            for (uint32_t pin = 0; pin < kPins.size(); ++pin) {
                const AlternateFunction& route = chip.routes[kPins[pin]];
                if (route.kind == SignalKind::UsartTx && route.index == i && chip.uartLinked[kPins[pin]])
                    out[count++] = {f.startNs, f.bitPeriodNs, f.stopNs, pin, f.bits, f.totalBits, static_cast<uint8_t>(f.inverted ? 1 : 0)};
            }
        }
    }
    return count;
}

// O RX que o pino alimenta decodifica o quadro de antemao; so' um receptor ligado, fora do meio duplex.
int32_t acceptUartFrame(LsdnMcuAdapter* adapter, const LsdnUartFrame* frame) {
    if (!frame || frame->pin >= kPins.size()) return 0;
    Chip& chip = adapterOf(adapter).chip;
    const uint32_t line = kPins[frame->pin];
    const AlternateFunction& route = chip.routes[line];
    if (!chip.uartLinked[line] || route.kind != SignalKind::UsartRx) return 0;
    Usart& u = chip.usarts[route.index];
    if (!u.rxOn() || u.halfDuplex() || usartRxLine(chip, route.index) != line) return 0;
    const UartFrameOut f{frame->start_ns, frame->bit_period_ns, frame->stop_ns, frame->bits, frame->total_bits, frame->inverted != 0};
    const int32_t accepted = usartPredictRx(u, f) != 0 ? 1 : 0;
    static FILE* debug = [] { const char* p = std::getenv("LASECSIMUL_UART_LINK_LOG"); return p ? std::fopen(p, "w") : nullptr; }();
    if (debug) std::fprintf(debug, "%d start=%llu bit=%llu bits=%x n=%u stop=%llu | phase=%d level=%d sample=%llu end=%llu\n", accepted,
                            (unsigned long long)f.startNs, (unsigned long long)f.bitPeriodNs, f.bits, f.totalBits, (unsigned long long)f.stopNs,
                            int(u.rxPhase), int(u.rxLevel), (unsigned long long)u.rxSampleNs, (unsigned long long)u.rxEndNs);
    return accepted;
}

/* ABI 3.12: o menor tempo entre outro MCU mudar um pino que chega a este e o firmware ver sem pedir. Uma EXTI no numero do pino,
 * um canal de timer que captura, o ETR e o BKIN, um SPI escravo, o MISO e o I2C: na hora (0). O RX de uma USART (ou o TX em meio
 * duplex): o fim do primeiro quadro que comecar, a amostra do stop. Um GPIO que o firmware so' le, uma saida: nada. */
uint64_t peerLookahead(LsdnMcuAdapter* adapter) {
    const Chip& chip = adapterOf(adapter).chip;
    uint64_t lookahead = UINT64_MAX;
    for (uint32_t line = 0; line < kLineCount; ++line) {
        if (!chip.peerReachable[line]) continue;
        if (((chip.extiArmed >> (line % 16)) & 1u) != 0) return 0;
        const AlternateFunction& route = chip.routes[line];
        switch (route.kind) {
        case SignalKind::None:
            break;
        case SignalKind::UsartTx:
        case SignalKind::UsartRx: {
            const Usart& u = chip.usarts[route.index];
            if (route.kind == SignalKind::UsartTx && !u.halfDuplex()) break;
            if (!u.rxOn()) break;
            const uint64_t frame = u.bitPeriodNs * (1u + u.dataBits + (u.parityEn ? 1u : 0u)) + u.bitPeriodNs / 2u;
            lookahead = std::min(lookahead, frame);
            break;
        }
        case SignalKind::TimCh:
        case SignalKind::TimChN:
            if (((chip.timers[route.index / 4].wave.inputs >> (route.index % 4)) & 1u) != 0) return 0;
            break;
        case SignalKind::SpiSck:
        case SignalKind::SpiMosi:
        case SignalKind::SpiNss:
            if (chip.spis[route.index].slave.enabled) return 0;
            break;
        default: // ETR, BKIN, MISO, I2C
            return 0;
        }
    }
    return lookahead;
}

void setSpiPairsMiso(LsdnMcuAdapter* adapter, const uint32_t* clocks, const uint32_t* datas, const uint32_t* misos, uint32_t count) {
    Chip& chip = adapterOf(adapter).chip;
    const auto line = [](uint32_t pin) { return pin < kPins.size() ? uint32_t(kPins[pin]) : kNoLine; };
    chip.spiPairs.clear();
    for (uint32_t i = 0; i < count; ++i) chip.spiPairs.push_back({line(clocks[i]), line(datas[i]), misos ? line(misos[i]) : kNoLine});
    spisRefreshSilence(chip);
}
void setSpiPairs(LsdnMcuAdapter* adapter, const uint32_t* clocks, const uint32_t* datas, uint32_t count) {
    setSpiPairsMiso(adapter, clocks, datas, nullptr, count);
}

// O pino que leva SDA ou SCL do barramento `bus` agora.
int32_t resolveI2cPin(LsdnMcuAdapter* adapter, uint32_t bus, uint8_t sda, uint32_t* pin) {
    const Chip& chip = adapterOf(adapter).chip;
    for (uint32_t i = 0; i < kPins.size(); ++i) {
        const AlternateFunction& route = chip.routes[kPins[i]];
        if (route.kind != (sda ? SignalKind::I2cSda : SignalKind::I2cScl) || route.index != bus) continue;
        if (pin) *pin = i;
        return 1;
    }
    return 0;
}

// ABI 3.12: as saidas quietas -- o que sai por elas nao volta ao firmware e nenhuma EXTI vigia o numero do pino. Uma escrita
// que so' move estas nao espera o Core. [0]: as linhas das portas A-D. [1]: bits 0-5 as USARTs (o TX), 16-29 os timers
// (CHn e CHnN), e em 32-47 a mascara de EXTI com que isto foi calculado (o QEMU compara com a dele).
void refreshQuietWords(Chip& chip) {
    chip.quietStale = false;
    chip.quietWords = {};
    // `mask` 1: so' o que volta a este MCU (as escritas: a resposta de outro passa pelo teto de get_peer_lookahead_ns); 3: a
    // qualquer MCU (o despertar quieto, que nem a interrupcao armada de outro MCU ve).
    const auto quiet = [&chip](uint32_t line, uint8_t mask) {
        return (chip.feedsBack[line] & mask) == 0 && ((chip.extiArmed >> (line % 16)) & 1u) == 0;
    };
    const auto modules = [&](uint8_t mask) {
        uint32_t loud = 0; // os que tem uma saida que nao e' quieta
        for (uint32_t line = 0; line < kLineCount; ++line) {
            if (quiet(line, mask)) continue;
            const AlternateFunction& route = chip.routes[line];
            if (route.kind == SignalKind::UsartTx) loud |= 1u << route.index;
            // CHn e CHnN levam o timer e o canal (timChannel: timer * 4 + canal - 1)
            if (route.kind == SignalKind::TimCh || route.kind == SignalKind::TimChN) loud |= 1u << (16 + route.index / 4);
        }
        uint64_t bits = 0;
        for (uint32_t i = 0; i < kUsartCount; ++i)
            if (((loud >> i) & 1u) == 0) bits |= 1ull << i;
        for (uint32_t i = 0; i < kTimerCount; ++i)
            if (((loud >> (16 + i)) & 1u) == 0) bits |= 1ull << (16 + i);
        return bits;
    };
    for (uint32_t line = 0; line < std::min<uint32_t>(kLineCount, 64); ++line)
        if (quiet(line, 1)) chip.quietWords[0] |= 1ull << line;
    chip.quietWords[1] = modules(1) | static_cast<uint64_t>(chip.extiArmed & 0xFFFFu) << 32;
    chip.quietModulesAny = modules(3);
}

uint32_t guestInputs(LsdnMcuAdapter* adapter, uint64_t, uint64_t* words, uint32_t count) {
    const Chip& chip = adapterOf(adapter).chip;
    std::array<uint64_t, 16> w{};
    for (uint32_t port = 0; port < std::min<uint32_t>(kPortCount, 8); ++port) {
        // a entrada digital de um pino analogico (MODER 11) fica desligada e le 0 (RM0090 8.3.12)
        uint32_t analog = chip.ports[port].moder & (chip.ports[port].moder >> 1) & 0x55555555u;
        analog = (analog | (analog >> 1)) & 0x33333333u;
        analog = (analog | (analog >> 2)) & 0x0F0F0F0Fu;
        analog = (analog | (analog >> 4)) & 0x00FF00FFu;
        analog = (analog | (analog >> 8)) & 0x0000FFFFu;
        w[port / 4] |= static_cast<uint64_t>(static_cast<uint16_t>(chip.levels[port] & ~analog)) << (16 * (port % 4));
    }
    for (uint32_t channel = 0; channel < kAdcLines.size(); ++channel)
        w[2 + channel / 4] |= static_cast<uint64_t>(chip.tenthsMv[kAdcLines[channel]]) << (16 * (channel % 4));
    bool armed = chip.extiArmed != 0;
    for (const Timer& t : chip.timers) armed = armed || t.wave.inputs != 0; // uma borda que ele captura ou conta
    for (const stm32::Spi& spi : chip.spis) armed = armed || spi.slave.enabled;
    for (const stm32::I2c& i2c : chip.i2cs) armed = armed || i2c.armed;
    if (armed) w[12] |= 1ull << 32;
    for (uint32_t i = 0; i < kSpiCount; ++i) w[13] |= spiGuestForecast(chip.spis[i]) << (8 * i);
    if (chip.quietStale) refreshQuietWords(const_cast<Chip&>(chip));
    w[14] = chip.quietWords[0];
    w[15] = chip.quietWords[1];
    if (words) std::copy_n(w.begin(), std::min<size_t>(count, w.size()), words);

    uint32_t flags = armed ? LSDN_GUEST_INTERRUPT_ARMED : 0u;
    if (!chip.guestEvents.empty()) flags |= LSDN_GUEST_PENDING_PCNT;
    for (const Usart& u : chip.usarts)
        if (!u.rxFifo.empty() || !u.rxTimed.empty()) flags |= LSDN_GUEST_PENDING_UART_RX;
    return flags;
}

uint32_t wakeups(LsdnMcuAdapter* adapter, uint64_t nowNs, uint64_t* delayNs, uint64_t* hardDueNs, uint32_t count) {
    if (!delayNs || !hardDueNs || count < kModuleCount) return 0;
    const Chip& chip = adapterOf(adapter).chip;
    std::fill_n(delayNs, kModuleCount, kNever);
    std::fill_n(hardDueNs, kModuleCount, kNever);
    for (uint32_t i = 0; i < kUsartCount; ++i) {
        delayNs[kFirstUsartModule + i] = nextUsartWakeupDelayNs(chip.usarts[i], nowNs);
        hardDueNs[kFirstUsartModule + i] = usartGuestDueNs(chip.usarts[i]);
    }
    for (uint32_t i = 0; i < kTimerCount; ++i)
        if (chip.timers[i].watched != 0)
            delayNs[kFirstTimerModule + i] = delayUntilNs(stm32::timerNextEdgeNs(chip.timers[i].wave, chip.timers[i].watched, nowNs), nowNs);
    for (uint32_t i = 0; i < kSpiCount; ++i) delayNs[kFirstSpiModule + i] = delayUntilNs(chip.spis[i].dueNs, nowNs);
    for (uint32_t i = 0; i < kI2cCount; ++i) delayNs[kFirstI2cModule + i] = delayUntilNs(i2cNextDueNs(chip.i2cs[i]), nowNs);
    return kModuleCount;
}

void guestInterface(LsdnMcuAdapter*, LsdnGuestInterface* out) {
    *out = {};
    out->pushed_word_count = 2;
    out->pushed_word_address[0] = kGpioBase + 0x10;                  // GPIOA_IDR: os pads das portas A-D
    out->pushed_word_address[1] = kGpioBase + 4 * kGpioBytes + 0x10; // GPIOE_IDR: os de E-H
    out->digital_reset_address = kSocBase + kSocReset;
    out->reset_pin_address = kSocBase + kSocNrst;  // o NRST segura o chip em reset, sem cortar a energia
}

uint32_t drainGuestEvents(LsdnMcuAdapter* adapter, LsdnGuestEvent* out, uint32_t cap) {
    uint32_t count = 0;
    Chip& chip = adapterOf(adapter).chip;
    for (; !chip.guestEvents.empty() && count < cap; chip.guestEvents.pop_front()) out[count++] = chip.guestEvents.front();
    for (uint32_t i = 0; i < kUsartCount; ++i) {
        for (auto& rx = chip.usarts[i].rxFifo; !rx.empty() && count < cap; rx.pop_front())
            out[count++] = LsdnGuestEvent{i, rx.front(), LSDN_GUEST_EVENT_UART_RX, 0};
        for (auto& rx = chip.usarts[i].rxTimed; !rx.empty() && count < cap; rx.pop_front())
            out[count++] = LsdnGuestEvent{rx.front().first, rx.front().second | (uint64_t(i) << 32), LSDN_GUEST_EVENT_UART_RX_AT, 0};
    }
    return count;
}

const char* checkFirmware(LsdnMcuAdapter* adapter, const char* path) {
    std::string& text = adapterOf(adapter).firmwareProblem;
    const std::optional<std::string> problem =
        stm32FirmwareProblem(path ? path : "", Stm32Memory{kChipName, kFlash, kSram, kCcm});
    text = problem.value_or(std::string());
    return problem ? text.c_str() : nullptr;
}

const LsdnMcuVTable kVTable = [] {
    LsdnMcuVTable v{};
    v.create = create;
    v.build_launch_args = buildLaunchArgs;
    v.get_memory_regions = memoryRegions;
    v.get_pin_map = pinMap;
    v.create_modules = createModules;
    v.destroy = destroy;
    v.set_pin_transitions_observed = setPinObserved;
    v.resolve_i2c_pin = resolveI2cPin;
    v.set_spi_byte_pairs = setSpiPairs;
    v.set_spi_byte_pairs_miso = setSpiPairsMiso;
    v.get_guest_inputs = guestInputs;
    v.get_wakeups = wakeups;
    v.get_guest_interface = guestInterface;
    v.drain_guest_events = drainGuestEvents;
    v.check_firmware = checkFirmware;
    v.set_pin_steady = setPinSteady;
    v.set_pin_feeds_back = setPinFeedsBack;
    v.get_quiet_modules = quietModules;
    v.set_pin_peer_reachable = setPinPeerReachable;
    v.get_peer_lookahead_ns = peerLookahead;
    v.set_pin_uart_link = setPinUartLink;
    v.drain_uart_frames = drainUartFrames;
    v.accept_uart_frame = acceptUartFrame;
    return v;
}();

} // namespace

extern "C" LSDN_EXPORT const LsdnMcuVTable* lsdn_get_mcu_vtable(uint32_t* abiMajor, uint32_t* abiMinor) {
    *abiMajor = LSDN_MCU_ABI_VERSION_MAJOR;
    *abiMinor = LSDN_MCU_ABI_VERSION_MINOR;
    return &kVTable;
}
