/* O SPI de um STM32 no fio. Os registradores, as flags, o CRC e as interrupcoes sao do QEMU (hw/ssi/stm32_spi.c); ele conta o
 * que o transmissor toma, o modo e as leituras do DR, e os dois lados fazem os mesmos quadros nos mesmos instantes: um comeca
 * com o dado entregue ao transmissor parado, ou onde o anterior acabou. As bordas sao do motor comum (SpiWire.hpp).
 *
 * O primeiro quadro que chega depois de uma leitura do DR vai ao QEMU (o que liga o RXNE); os outros se perdem no chip
 * tambem (OVR). Com o CRC vao todos. */
#pragma once

#include <cstdint>
#include <cstdio>
#include <deque>

#include "Stm32Chip.hpp"
#include "lasecsimul/adapter/SpiWire.hpp"

namespace stm32 {

// O que o QEMU conta (STM32_SPI_*) e o que ele ouve, em deslocamentos a partir da base do SPI.
constexpr uint64_t kSpiTell = 0x200;
enum SpiTold : uint32_t { kSpiSend, kSpiCrc, kSpiMode, kSpiRead, kSpiSlaveMode };
constexpr uint32_t kSpiReceived = 0x300, kSpiTaken = 0x304, kSpiFault = 0x308;

struct Spi : lasecsimul::adapter::SpiWire {
    struct Event {
        uint32_t offset, value;
    };

    uint32_t mode = 0; // o CR1, e o SSOE do CR2 no bit 16
    uint64_t hz = 0;   // o relogio do barramento
    bool txFull = false, crcFull = false;
    uint16_t tx = 0, crc = 0;
    bool rxFull = false; // o RXNE, como o QEMU o ve
    uint8_t rxHigh = 0;
    bool nssLow = true;  // o pino NSS; sem pino nenhum, o chip le 0
    lasecsimul::adapter::SpiSlaveWire slave;
    std::deque<Event> events;

    bool on(unsigned bit) const { return ((mode >> bit) & 1u) != 0; }
    bool enabled() const { return on(6); }
    bool master() const { return enabled() && on(2); }
    bool wide() const { return on(11); }
    bool lsbFirst() const { return on(7); }
    bool oneLine() const { return on(15); }                              // BIDIMODE
    bool onlySends() const { return oneLine() && on(14); }               // BIDIOE
    bool onlyReceives() const { return oneLine() ? !on(14) : on(10); }   // RXONLY
    bool softwareNss() const { return on(9); }
    bool hardwareNssOut() const { return on(16) && !softwareNss(); } // SSOE

    // Desligado no meio de um quadro, ele so' solta os pinos no fim (RM0090 28.3.8).
    bool drives() const { return master() || phase != lasecsimul::adapter::SpiPhase::Idle; }
    PadLevel sckPad() const { return {drives(), clkOutputLevel}; }
    PadLevel mosiPad() const { return {drives() && !onlyReceives(), mosiOutputLevel}; }
    PadLevel misoPad() const { return {slave.enabled && slave.selected && !onlyReceives(), slave.miso()}; }
    PadLevel nssPad() const { return {drives() && hardwareNssOut(), false}; }
};

inline uint16_t spiOrder(const Spi& spi, uint16_t frame, bool wide) {
    if (!spi.lsbFirst()) return frame;
    uint16_t reversed = 0;
    for (unsigned bits = wide ? 16 : 8, i = 0; i < bits; ++i) reversed = static_cast<uint16_t>((reversed << 1) | ((frame >> i) & 1u));
    return reversed;
}

inline void spiGive(Spi& spi, uint16_t data, bool always) {
    if (lasecsimul::adapter::spiEngineTraceEnabled())
        std::fprintf(stderr, "[SPI_ENGINE] received %04x, %s\n", data, always || !spi.rxFull ? "to the guest" : "lost");
    if (always || !spi.rxFull) spi.events.push_back({kSpiReceived, data});
    spi.rxFull = true;
}

// Um quadro de 16 bits sao dois pedacos do motor; o rotulo diz qual.
enum SpiPart : uint32_t { kWholeFrame, kFirstHalf, kSecondHalf };

inline void spiPushFrame(Spi& spi, uint16_t data) {
    using namespace lasecsimul::adapter;
    const uint32_t flags = (spi.onlySends() ? 0u : kSpiRxCaptureBit) | (spi.on(0) ? kSpiCphaBit : 0u);
    data = spiOrder(spi, data, spi.wide());
    if (spi.wide()) spi.pendingBytes.push_back((data >> 8) | flags | (kFirstHalf << kSpiTagShift));
    spi.pendingBytes.push_back((data & 0xFFu) | flags | ((spi.wide() ? kSecondHalf : kWholeFrame) << kSpiTagShift));
}

// O que o mestre faz com a linha livre em `atNs`.
inline void spiNext(Spi& spi, uint64_t atNs) {
    using namespace lasecsimul::adapter;
    if (spi.phase != SpiPhase::Idle) return;
    if (spi.pendingBytes.empty()) {
        if (!spi.master()) return;
        if (spi.onlyReceives()) {
            spiPushFrame(spi, 0);
        } else if (spi.txFull) {
            spi.txFull = false;
            spiPushFrame(spi, spi.tx);
        } else if (spi.crcFull) {
            spi.crcFull = false;
            spiPushFrame(spi, spi.crc);
        } else {
            return;
        }
    }
    // Um quadro que emenda no anterior conta do comeco da sequencia, como no QEMU.
    spiStart(spi, spi.silence, atNs, spi.wirePeriodPs != 0 && spiEdgeDueNs(spi, 0) == atNs);
}

// Tudo o que acontece ate' `nowNs`, inclusive.
inline void spiRun(Spi& spi, uint64_t nowNs) {
    using namespace lasecsimul::adapter;
    while (spi.phase != SpiPhase::Idle && spi.dueNs <= nowNs) {
        const uint64_t atNs = spi.dueNs;
        spiAdvance(spi);
        for (; !spi.rxBytes.empty(); spi.rxBytes.pop_front()) {
            const uint32_t part = spi.rxBytes.front() >> kSpiTagShift;
            const uint8_t data = static_cast<uint8_t>(spi.rxBytes.front());
            if (part == kFirstHalf) spi.rxHigh = data;
            else if (part == kSecondHalf) spiGive(spi, spiOrder(spi, static_cast<uint16_t>(spi.rxHigh << 8 | data), true), spi.on(13));
            else spiGive(spi, spiOrder(spi, data, false), spi.on(13));
        }
        spiNext(spi, atNs);
    }
}

// O NSS, do pino ou do registrador: seleciona o escravo, e derruba um mestre que nao o dirige (RM0090 28.3.10, MODF).
inline void spiRefreshSelect(Spi& spi) {
    const bool low = spi.softwareNss() ? !spi.on(8) : spi.nssLow;
    spi.slave.select(low);
    if (!spi.master() || spi.softwareNss() || spi.hardwareNssOut() || !low) return;
    spi.mode &= ~(1u << 6 | 1u << 2);
    spi.crcFull = false;
    spi.events.push_back({kSpiFault, 0});
}

inline void spiRefreshClock(Spi& spi, uint64_t hz) {
    spi.hz = hz;
    if (hz != 0) spi.bitPeriodPs = (2ull << ((spi.mode >> 3) & 7u)) * 1'000'000'000'000ull / hz; // stm32_spi_bit_ps
}

inline void spiSetMode(Spi& spi, uint32_t mode, uint64_t nowNs) {
    spi.mode = mode;
    spiRefreshClock(spi, spi.hz);
    if (!spi.enabled()) spi.crcFull = false; // o quadro no fio termina, e o dado que espera fica
    spi.cpol = spi.on(1);
    if (spi.phase == lasecsimul::adapter::SpiPhase::Idle) spi.clkOutputLevel = spi.cpol;
    spi.slave.configure(spi.enabled() && !spi.on(2), spi.cpol, spi.on(0), spi.wide() ? 16 : 8);
    spiRefreshSelect(spi);
    spiNext(spi, nowNs);
}

inline void spiTold(Spi& spi, uint32_t what, uint32_t value, uint64_t nowNs) {
    spiRun(spi, nowNs);
    switch (what) {
    case kSpiSend:
        if (!spi.on(2)) {
            spi.slave.load(spiOrder(spi, static_cast<uint16_t>(value), spi.wide()));
            return;
        }
        spi.tx = static_cast<uint16_t>(value);
        spi.txFull = true;
        break;
    case kSpiCrc:
        spi.crc = static_cast<uint16_t>(value);
        spi.crcFull = true;
        break;
    case kSpiMode:
    case kSpiSlaveMode: spiSetMode(spi, value, nowNs); return;
    case kSpiRead: spi.rxFull = false; return;
    default: return;
    }
    spiNext(spi, nowNs);
}

// Um pino de entrada do SPI mudou.
inline void spiSlaveEvents(Spi& spi) {
    using lasecsimul::adapter::SpiSlaveEvent;
    for (; !spi.slave.events.empty(); spi.slave.events.pop_front()) {
        const auto& event = spi.slave.events.front();
        if (event.kind == SpiSlaveEvent::TxTaken) spi.events.push_back({kSpiTaken, 0});
        else spiGive(spi, spiOrder(spi, event.data, spi.wide()), true);
    }
}
inline void spiSckInput(Spi& spi, bool level) {
    spi.slave.clock(level);
    spiSlaveEvents(spi);
}
// O dado que entra: no mestre pelo MISO, no escravo pelo MOSI; com uma linha so', o contrario.
inline void spiMosiInput(Spi& spi, bool level, uint64_t nowNs) {
    if (!spi.oneLine()) spi.slave.mosi = level;
    else if (spi.on(2)) lasecsimul::adapter::spiMisoInputAt(spi, level, nowNs);
}
inline void spiMisoInput(Spi& spi, bool level, uint64_t nowNs) {
    if (!spi.oneLine()) lasecsimul::adapter::spiMisoInputAt(spi, level, nowNs);
    else if (!spi.on(2)) spi.slave.mosi = level;
}
inline void spiNssInput(Spi& spi, bool level) {
    spi.nssLow = !level;
    spiRefreshSelect(spi);
}

} // namespace stm32
