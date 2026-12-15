/* Um SPI no fio, igual em qualquer MCU. Nasceu no adaptador do ESP32 e serve ao STM32.
 *
 * SpiWire e' o mestre: as bordas de SCK e MOSI nos quatro modos, o MISO amostrado na borda de captura, e os blocos sem
 * bordas quando o circuito nao precisa delas (mcu_abi.h 3.7). O adaptador poe cpol, cpha (em cada pedaco) e bitPeriodPs,
 * empilha pedacos em pendingBytes e, com o motor parado, chama spiStart com o que o roteamento permite (SpiSilence); no
 * despertar em dueNs, spiAdvance e de novo spiStart. O que o MISO trouxe fica em rxBytes.
 *
 * SpiSlaveWire e' o escravo: o relogio e a selecao vem do circuito, e o que o chip ve sai em `events`. */
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>

#include "lasecsimul/adapter/WireTime.hpp"
#include "lasecsimul/mcu_abi.h"

namespace lasecsimul::adapter {

inline constexpr uint64_t kSpiDefaultBitPeriodPs = 1'000'000; // 1 MHz ate' o chip dizer o periodo
inline constexpr size_t kSpiBlockBytes = 64;                  // pedacos por bloco sem bordas

/* Um pedaco, de 1 a 8 bits: [7:0] os bits do MOSI (o primeiro no bit 7), bit 8 amostrar o MISO, [11:9] 8 - bits, bit 13 so'
 * o tempo passa, sem SCK, bit 14 CPHA, [31:16] um rotulo. O que o MISO trouxe volta no mesmo formato, com os bits dele em
 * [7:0] e o bit 8 ligado. */
inline constexpr uint32_t kSpiRxCaptureBit = 1u << 8;
inline constexpr uint32_t kSpiNoClockBit = 1u << 13;
inline constexpr uint32_t kSpiCphaBit = 1u << 14;
inline constexpr uint32_t kSpiShortShift = 9;
inline constexpr uint32_t kSpiTagShift = 16;

enum class SpiPhase : uint8_t {
    Idle,
    Edges,     // as 2n bordas de SCK do pedaco em curso, na ordem do modo (CPOL/CPHA)
    Silent,    // um bloco de pedacos sem bordas (ver SpiSilence): um despertar so', no fim dele
};

// Quem precisa das bordas do SPI. Resolvido quando o roteamento ou o circuito muda, nunca por byte.
enum class SpiSilence : uint8_t {
    Edges,      // alguem no no' reage a cada borda: bit a bit
    Unobserved, // ninguem: o bloco so' ocupa o tempo dele
    Sampled,    // so' instrumentos que o Core alimenta com os bytes anunciados (drain_spi_bytes)
    Slaves,     // escravos que aceitam bytes inteiros (set_spi_byte_pairs), nos modos 0 e 3
};

/** Um byte recebido num bloco sem bordas, ate' a ultima amostragem dele passar (ver spiFlushRx). */
struct SpiSilentRx {
    uint64_t sampledNs = 0;
    uint32_t seq = 0;
    uint32_t entry = 0; // formato de rxBytes, com os bits ainda em 0
    uint8_t mask = 0xFF;
    uint8_t data = 0;
    bool answered = false; // `data` veio do escravo (ou do proprio MOSI): nao e' o nivel parado do MISO
};

struct SpiWire {
    bool misoInput = false;
    bool clkOutputLevel = false;
    bool mosiOutputLevel = false;
    bool cpol = false; // SCK ocioso em alto

    std::deque<uint32_t> pendingBytes;
    SpiPhase phase = SpiPhase::Idle;
    uint8_t edge = 0;      // bordas ja' feitas do pedaco em curso (1..2n)
    uint8_t chunkBits = 8;
    bool cpha = false;
    bool noClock = false;
    uint8_t shiftByte = 0;
    bool captureRx = false;
    uint16_t rxIndex = 0;
    uint8_t rxShift = 0;
    std::deque<uint32_t> rxBytes; // o que chegou, para o chip levar ao QEMU
    uint64_t bitPeriodPs = kSpiDefaultBitPeriodPs;
    // Inicio da sequencia continua de pedacos em curso e os bits dela antes do pedaco atual: toda borda e'
    // medida daqui (spiEdgeDueNs), sem somar o arredondamento de cada byte.
    uint64_t wireStartNs = 0;
    uint64_t wireBits = 0;
    uint64_t wirePeriodPs = 0;
    uint64_t dueNs = LSDN_QEMU_MODULE_NO_WAKEUP;

    // Blocos sem bordas: por onde eles passam, os bytes anunciados ao Core e ainda nao drenados, e os recebidos
    // esperando a ultima amostragem.
    SpiSilence silence = SpiSilence::Edges;
    bool misoIsMosi = false; // o MISO escolheu o proprio pad do MOSI
    uint32_t silentClockPin = LSDN_SPI_WIRE_NO_PIN;
    uint32_t silentDataPin = LSDN_SPI_WIRE_NO_PIN;
    uint32_t silentBits = 0;
    bool silentMosi = false; // o ultimo bit do bloco, onde o MOSI fica
    std::deque<LsdnSpiWireByte> tap;
    std::deque<SpiSilentRx> silentRx;
    uint32_t nextRxSeq = 0;
};

// LASECSIMUL_SPI_ENGINE_TRACE=1: cada byte do motor SPI (chegada, início no fio) e o CS de hardware.
inline bool spiEngineTraceEnabled() {
    static const bool enabled = [] {
        const char* value = std::getenv("LASECSIMUL_SPI_ENGINE_TRACE");
        return value != nullptr && value[0] != 0 && std::strcmp(value, "0") != 0;
    }();
    return enabled;
}

// Instante da borda `edge` (1.., uma a cada meio periodo) do pedaco em curso. O periodo vem em ps
// e cada borda e' arredondada uma unica vez a partir do inicio da sequencia, nunca somada a anterior: a
// 80 MHz (12,5 ns) o SCK sai a 80 MHz na media e o byte dura 100 ns, em vez de 12 ns por bit
// (83 MHz); uma borda atrasada tambem nao empurra as seguintes.
inline uint64_t spiEdgeDueNs(const SpiWire& spi, uint64_t edge) {
    return addDelayNs(spi.wireStartNs, ((2u * spi.wireBits + edge) * spi.wirePeriodPs / 2u + 500u) / 1000u);
}

// Fim do pedaco: o que o MISO trouxe fica pronto para o Core levar ao QEMU. Sem teto pequeno: num DMA
// longo milhares de bytes esperam aqui entre duas sincronizacoes, e o QEMU segura o fim da transacao ate'
// chegarem todos (esp32_spi_finish).
inline void spiFinishRx(SpiWire& spi) {
    if (spi.captureRx && spi.rxBytes.size() < (1u << 20))
        spi.rxBytes.push_back(spi.rxShift | kSpiRxCaptureBit | (static_cast<uint32_t>(spi.rxIndex) << 16));
    spi.captureRx = false;
}

// Os bytes recebidos sem bordas cuja ultima amostragem ja' passou vao para rxBytes: com a resposta do escravo,
// ou com o nivel em que o MISO ficou parado.
inline void spiFlushRx(SpiWire& spi, uint64_t nowNs) {
    while (!spi.silentRx.empty() && spi.silentRx.front().sampledNs <= nowNs) {
        const SpiSilentRx& rx = spi.silentRx.front();
        const uint8_t data = rx.answered ? rx.data : spi.misoInput ? 0xFFu : 0x00u;
        if (spi.rxBytes.size() < (1u << 20)) spi.rxBytes.push_back(rx.entry | (data & rx.mask));
        spi.silentRx.pop_front();
    }
}

inline void spiMisoInputAt(SpiWire& spi, bool level, uint64_t nowNs) {
    if (level != spi.misoInput) spiFlushRx(spi, nowNs); // os ja' amostrados ficam com o nivel de antes
    spi.misoInput = level;
}

// Uma borda do pedaco em curso. SCK sai de CPOL e volta a ele: as bordas impares sao as de ida
// ("leading"), as pares as de volta. Com CPHA 0 o bit ja' esta' no MOSI antes da primeira borda, a de ida
// captura e a de volta poe o proximo bit; com CPHA 1 a de ida poe o bit e a de volta captura (ESP32 TRM:
// CK_IDLE_EDGE da' o CPOL e CK_OUT_EDGE xor CK_IDLE_EDGE o CPHA).
inline void spiAdvance(SpiWire& spi) {
    switch (spi.phase) {
        case SpiPhase::Idle:
            return;

        case SpiPhase::Edges: {
            const uint32_t k = ++spi.edge;
            const uint32_t bit = (k - 1u) / 2u;
            const bool leading = (k & 1u) != 0;
            if (!spi.noClock) {
                spi.clkOutputLevel = leading != spi.cpol;
                if (leading == !spi.cpha) {
                    // Borda de captura: o escravo amostra o MOSI e o mestre o MISO (que o escravo ainda
                    // nao mudou nesta borda).
                    if (spi.captureRx && spi.misoInput) spi.rxShift = static_cast<uint8_t>(spi.rxShift | (0x80u >> bit));
                } else {
                    const uint32_t next = spi.cpha ? bit : bit + 1u;
                    if (next < spi.chunkBits) spi.mosiOutputLevel = (spi.shiftByte & (0x80u >> next)) != 0;
                }
            }
            if (k >= 2u * spi.chunkBits) {
                spiFinishRx(spi);
                spi.wireBits += spi.chunkBits;
                spi.phase = SpiPhase::Idle;
                spi.dueNs = LSDN_QEMU_MODULE_NO_WAKEUP;
            } else {
                spi.dueNs = spiEdgeDueNs(spi, k + 1u);
            }
            if (spiEngineTraceEnabled())
                std::fprintf(stderr, "[SPI_ENGINE] edge %u sck=%d mosi=%d next=%llu\n", k, spi.clkOutputLevel ? 1 : 0,
                             spi.mosiOutputLevel ? 1 : 0, static_cast<unsigned long long>(spi.dueNs));
            return;
        }

        case SpiPhase::Silent:
            spiFlushRx(spi, UINT64_MAX);
            spi.mosiOutputLevel = spi.silentMosi;
            spi.wireBits += spi.silentBits;
            spi.phase = SpiPhase::Idle;
            spi.dueNs = LSDN_QEMU_MODULE_NO_WAKEUP;
            return;
    }
}

// Os escravos de byte inteiro esperam 8 bits com clock e a amostragem na subida: modos 0 e 3.
inline bool spiChunkSilent(const SpiWire& spi, SpiSilence silence, uint32_t mirrored) {
    if (silence == SpiSilence::Edges) return false;
    if (silence != SpiSilence::Slaves) return true;
    return ((mirrored >> kSpiShortShift) & 7u) == 0 && (mirrored & kSpiNoClockBit) == 0 &&
           ((mirrored & kSpiCphaBit) != 0) == spi.cpol;
}

// Todos os pedacos ja' espelhados que dispensam bordas viram um bloco: o Core e' avisado agora do que vai pelo
// fio e em que instantes, e o motor so' desperta no fim.
inline void spiStartSilentBlock(SpiWire& spi, SpiSilence silence) {
    const bool announce = silence != SpiSilence::Unobserved;
    uint32_t bits = 0;
    size_t count = 0;
    while (count < kSpiBlockBytes && !spi.pendingBytes.empty() && spiChunkSilent(spi, silence, spi.pendingBytes.front())) {
        const uint32_t mirrored = spi.pendingBytes.front();
        spi.pendingBytes.pop_front();
        ++count;
        const uint32_t chunkBits = 8u - ((mirrored >> kSpiShortShift) & 7u);
        const bool cpha = (mirrored & kSpiCphaBit) != 0, capture = (mirrored & kSpiRxCaptureBit) != 0;
        const uint8_t mask = static_cast<uint8_t>(0xFF00u >> chunkBits);
        const uint8_t data = static_cast<uint8_t>(mirrored) & mask;
        const uint64_t startNs = spiEdgeDueNs(spi, 2u * bits);
        bits += chunkBits;
        const uint32_t seq = spi.nextRxSeq;
        if (capture) {
            ++spi.nextRxSeq;
            spi.silentRx.push_back(SpiSilentRx{spiEdgeDueNs(spi, 2u * bits - (cpha ? 0u : 1u)), seq,
                                               kSpiRxCaptureBit | (mirrored & 0xFFFF0000u), mask, data, spi.misoIsMosi});
        }
        if (announce) {
            const bool noClock = (mirrored & kSpiNoClockBit) != 0;
            const uint32_t flags = (cpha ? LSDN_SPI_WIRE_CPHA : 0u) | (spi.cpol ? LSDN_SPI_WIRE_CPOL : 0u) |
                                   (noClock ? LSDN_SPI_WIRE_NO_CLOCK : 0u) | (capture ? LSDN_SPI_WIRE_CAPTURE : 0u);
            spi.tap.push_back(LsdnSpiWireByte{startNs, spi.wirePeriodPs, spi.silentClockPin, spi.silentDataPin, seq, data,
                                              static_cast<uint8_t>(chunkBits), static_cast<uint8_t>(flags), 0});
        }
        spi.silentMosi = ((data >> (8u - chunkBits)) & 1u) != 0;
    }
    if (spiEngineTraceEnabled())
        std::fprintf(stderr, "[SPI_ENGINE] block of %zu at=%llu period_ps=%llu silence=%d\n", count,
                     static_cast<unsigned long long>(spiEdgeDueNs(spi, 0)),
                     static_cast<unsigned long long>(spi.wirePeriodPs), static_cast<int>(silence));
    spi.silentBits = bits;
    spi.clkOutputLevel = spi.cpol;
    spi.phase = SpiPhase::Silent;
    spi.dueNs = spiEdgeDueNs(spi, 2u * bits);
}

// O proximo pedaco da fila, com o motor parado. `continues`: ele emenda no que acabou de terminar em `nowNs`, e as
// bordas continuam medidas do inicio da sequencia.
inline void spiStart(SpiWire& spi, SpiSilence silence, uint64_t nowNs, bool continues) {
    if (!continues || spi.wirePeriodPs != spi.bitPeriodPs) {
        spi.wireStartNs = nowNs;
        spi.wireBits = 0;
        spi.wirePeriodPs = spi.bitPeriodPs;
    }
    if (spiChunkSilent(spi, silence, spi.pendingBytes.front())) {
        spiStartSilentBlock(spi, silence);
        return;
    }

    const uint32_t mirrored = spi.pendingBytes.front();
    spi.pendingBytes.pop_front();
    spi.shiftByte = static_cast<uint8_t>(mirrored & 0xFFu);
    spi.captureRx = (mirrored & kSpiRxCaptureBit) != 0;
    spi.chunkBits = static_cast<uint8_t>(8u - ((mirrored >> kSpiShortShift) & 7u));
    spi.noClock = (mirrored & kSpiNoClockBit) != 0;
    spi.cpha = (mirrored & kSpiCphaBit) != 0;
    spi.rxIndex = static_cast<uint16_t>(mirrored >> kSpiTagShift);
    spi.rxShift = 0;
    if (spiEngineTraceEnabled())
        std::fprintf(stderr, "[SPI_ENGINE] start byte=%02x at=%llu period_ps=%llu queued=%zu\n", spi.shiftByte,
                     static_cast<unsigned long long>(nowNs), static_cast<unsigned long long>(spi.bitPeriodPs),
                     spi.pendingBytes.size());
    spi.edge = 0;
    spi.clkOutputLevel = spi.cpol;
    if (!spi.cpha && !spi.noClock) spi.mosiOutputLevel = (spi.shiftByte & 0x80u) != 0; // o 1o bit antes da 1a borda
    spi.phase = SpiPhase::Edges;
    if (spi.noClock) { // so' o tempo dos ciclos passa, sem SCK nem MOSI
        spi.edge = static_cast<uint8_t>(2u * spi.chunkBits - 1u);
        spi.dueNs = spiEdgeDueNs(spi, 2u * spi.chunkBits);
        return;
    }
    spi.dueNs = spiEdgeDueNs(spi, 1u);
}

// A resposta de um escravo a um byte anunciado por drain_spi_bytes (LSDN_SPI_CORE_MISO_BYTE): rx_seq << 32 | o byte.
inline void spiAnswerSilentByte(SpiWire& spi, uint64_t value) {
    const uint32_t seq = static_cast<uint32_t>(value >> 32);
    for (SpiSilentRx& rx : spi.silentRx) {
        if (rx.seq != seq) continue;
        rx.data = static_cast<uint8_t>(value);
        rx.answered = true;
        break;
    }
}

// drain_spi_bytes
inline uint32_t spiDrainTap(SpiWire& spi, LsdnSpiWireByte* out, uint32_t cap) {
    const uint32_t count = static_cast<uint32_t>(std::min<size_t>(cap, spi.tap.size()));
    std::copy_n(spi.tap.begin(), count, out);
    spi.tap.erase(spi.tap.begin(), spi.tap.begin() + count);
    return count;
}

/* ---- O escravo. O dado a enviar espera em `tx` e passa ao registrador de deslocamento na primeira borda do quadro; o bit
 * que o mestre vai amostrar primeiro ja' esta' no MISO antes dela quando CPHA = 0. */
enum class SpiSlaveEvent : uint8_t {
    TxTaken,  // o dado de `tx` comecou a sair: ha' lugar para o proximo
    Received, // um quadro inteiro chegou (`data`, o primeiro bit no mais alto)
};

struct SpiSlaveWire {
    struct Event {
        SpiSlaveEvent kind;
        uint16_t data;
    };

    bool enabled = false;
    bool cpol = false, cpha = false;
    uint8_t bits = 8;

    bool selected = false;
    bool sck = false, mosi = false;
    bool loaded = false; // ha' um dado em `tx`
    uint16_t tx = 0;
    uint16_t shiftOut = 0, shiftIn = 0;
    uint8_t edges = 0;   // bordas ja' vistas do quadro em curso
    std::deque<Event> events;

    bool busy() const { return edges != 0; }

    // O bit no MISO agora.
    bool miso() const {
        if (edges == 0) return cpha ? (shiftOut & 1u) != 0 : (((loaded ? tx : shiftOut) >> (bits - 1)) & 1u) != 0;
        const unsigned shown = cpha ? (edges - 1u) / 2u : edges / 2u; // o bit que a ultima borda de saida pos
        return ((shiftOut >> (bits - 1u - std::min<unsigned>(shown, bits - 1u))) & 1u) != 0;
    }

    void restart() {
        edges = 0;
        shiftIn = 0;
    }

    // Nova configuracao: o quadro pela metade se perde; o dado que espera em `tx` fica.
    void configure(bool on, bool idleHigh, bool secondEdge, uint8_t frameBits) {
        if (on == enabled && idleHigh == cpol && secondEdge == cpha && frameBits == bits) return;
        enabled = on;
        cpol = idleHigh;
        cpha = secondEdge;
        bits = frameBits;
        restart();
    }

    void load(uint16_t data) {
        tx = data;
        loaded = true;
    }

    void select(bool on) {
        if (on == selected) return;
        selected = on;
        restart();
    }

    void clock(bool level) {
        if (level == sck) return;
        sck = level;
        if (!enabled || !selected) return;
        const bool leading = level != cpol;
        if (edges == 0) {
            if (!leading) return; // o SCK voltando ao repouso depois de uma troca de modo
            if (loaded) {
                shiftOut = tx;
                loaded = false;
                events.push_back({SpiSlaveEvent::TxTaken, 0});
            }
        }
        ++edges;
        if (leading == !cpha) shiftIn = static_cast<uint16_t>((shiftIn << 1) | (mosi ? 1u : 0u));
        if (edges < 2u * bits - (cpha ? 0u : 1u)) return;
        if (edges == 2u * bits - (cpha ? 0u : 1u)) {
            events.push_back({SpiSlaveEvent::Received, shiftIn}); // a ultima amostragem
            if (!cpha) return;
        }
        // Todos os bits sairam: o MISO fica com o ultimo, ou mostra o primeiro do proximo quadro.
        restart();
    }
};

} // namespace lasecsimul::adapter
