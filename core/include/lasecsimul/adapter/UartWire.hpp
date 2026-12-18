/* O quadro de uma UART no fio, igual em qualquer MCU: start, dado (o bit menos significativo primeiro), paridade par ou
 * impar, stop de 1, 1,5 ou 2 bits; a amostragem do RX no meio de cada bit; o break e o quadro em repouso; os quadros
 * sem bordas quando ninguem observa o pino (mcu_abi.h 3.1); e os monitores fora da banda (monitor serial e o fio de um
 * receptor do circuito). Nasceu no adaptador do ESP32 e serve ao STM32; o que muda por chip e' como os registradores
 * dele chegam a estes campos (o formato, o periodo do bit) e como os bytes vao e voltam do QEMU.
 *
 * Um despertar por mudanca do nivel que sai e um por quadro que chega, nao um por bit: cada despertar custa ao Core um
 * ciclo inteiro do relogio. As amostras do RX sao feitas quando a linha muda (o nivel de antes valia ate' ali) e no meio
 * do stop; o resultado e' o mesmo que amostrar em cada instante.
 *
 * O adaptador: poe o formato e bitPeriodNs, empilha em txFifo o que transmitir e chama usartStartTx; nas bordas do RX,
 * usartSetRxLevel; antes de mudar o formato, usartSampleRxUntil; no despertar do modulo (nextUsartWakeupDelayNs), usartAdvanceDueWork. O que chegou fica em rxFifo
 * (byte | kUartRx*); usartGuestDueNs e' o prazo rigido para o guest ver um byte recebido. */
#pragma once

#include <algorithm>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <utility>

#include "lasecsimul/adapter/WireTime.hpp"
#include "lasecsimul/mcu_abi.h"
#include "lqemu/uart.h"

namespace lasecsimul::adapter {

inline constexpr uint64_t kUartDefaultBitPeriodNs = 8'680; // 115200 baud, rounded to ns

enum class UartRxPhase : uint8_t {
    Idle,
    Start,
    Data,
    Parity,
    Stop,
};

/** Tamanho máximo dos buffers de MONITOR (`UartWire::txMonitor`/`rxMonitor`) -- bem maior que o
 * FIFO real de hardware (128, `txFifo`/`rxFifo` abaixo) de propósito: o FIFO real é drenado pelo
 * firmware em microssegundos, o monitor só é drenado pela Extension a cada poll (hoje 500ms, ver
 * `mcuCommands.ts::openSerialMonitor`) -- precisa aguentar rajadas de log inteiras entre dois polls
 * sem estourar. */
inline constexpr size_t kUartMonitorCap = 8192;

/* Os erros de um quadro recebido, junto do byte em rxFifo: paridade; quadro (o primeiro stop em baixo); e break (tudo em
 * zero com o stop em baixo). O byte vai assim mesmo: quem o descarta ou nao e' o modelo do chip no QEMU. */
inline constexpr uint16_t kUartRxParityErr = 1u << 8, kUartRxFrameErr = 1u << 9, kUartRxBreak = 1u << 10;
inline constexpr uint16_t kUartRxBit8 = 1u << 11; // o nono bit de dado, nos formatos de 9 (STM32, AVR)

/* LQEMU (docs/85), a entrega do byte: um quadro como sai de um transmissor ligado so' a receptores de MCU (mcu_abi.h 3.13
 * set_pin_uart_link). Os bits do inicio ao ultimo antes do stop (bit 0 = o start), e a linha em 1 depois deles por stopNs; o
 * receptor do outro MCU os decodifica sem o circuito (usartPredictRx), e o byte chega ao guest dele no instante marcado. */
struct UartFrameOut {
    uint64_t startNs = 0;
    uint64_t bitPeriodNs = 0;
    uint64_t stopNs = 0;
    uint16_t bits = 0;
    uint8_t totalBits = 0;
    bool inverted = false; // o nivel no pino e' o contrario do logico (TXD_INV)
};

struct UartWire {
    bool rxLevel = true;  // nivel logico (depois de RXD_INV)
    bool txLevel = true;  // nivel no pino (depois de TXD_INV): em repouso, alto
    std::deque<uint16_t> rxFifo; // byte | erros (kUartRx*)
    std::deque<uint16_t> txFifo; // ate' 9 bits de dado
    bool txActive = false;
    uint16_t txFrame = 0x03FF;
    uint8_t txBitIndex = 0;
    uint8_t txTotalBits = 9; // start + dado + paridade: os bits antes do stop
    uint64_t txStopNs = kUartDefaultBitPeriodNs; // o stop deste quadro, no formato do inicio dele (como o QEMU)
    UartRxPhase rxPhase = UartRxPhase::Idle;
    uint8_t rxBitIndex = 0;
    uint16_t rxShift = 0;
    uint8_t rxOnes = 0;
    uint16_t rxErrors = 0;
    uint8_t dataBits = 8;
    bool parityEn = false;
    bool parityOdd = false;
    uint8_t stopHalfBits = 2;
    uint8_t dlBits = 0;
    bool txInv = false;
    bool rxInv = false;
    // O break: com a fila vazia, txBreakBits bits em 0. O QEMU do chip levanta o aviso de fim no mesmo instante (no
    // ESP32, TX_BRK_DONE em hw/char/esp32_uart.c).
    bool txBreakArmed = false;
    bool txBreaking = false;
    // Um quadro inteiro em repouso (o STM32 manda um ao ligar o TE): os dados esperam o fim dele.
    bool txIdling = false;
    uint8_t txBreakBits = 10;
    uint64_t bitPeriodNs = kUartDefaultBitPeriodNs;
    // Zero keeps the existing wire timing. STM32's experimental rational mode
    // supplies the reduced half-bit period in ps, shared with the owned engine.
    uint64_t halfPeriodNum = 0, halfPeriodDen = 0;
    LqClock txClock{}, rxSampleClock{}, rxPacedClock{};
    LqUartFrame txSignal{};
    bool txClockValid = false, txSignalActive = false, rxRational = false;
    bool txBreakRational = false, txBreakInverted = false, rxPacedClockValid = false;
    // Ver usartTxTransitionsUnobserved(): recalculado a cada entrada do modulo (escrita no FIFO ou
    // wakeup) e aplicado so' quando um frame comeca, nunca no meio dele.
    bool txSilentFramesAllowed = false;
    bool txFrameSilent = false;
    uint64_t txDueNs = LSDN_QEMU_MODULE_NO_WAKEUP;
    uint64_t rxDueNs = LSDN_QEMU_MODULE_NO_WAKEUP; // a amostra do stop: o fim do quadro que chega
    uint64_t rxSampleNs = 0; // a proxima amostra; so' vale fora de Idle
    // Ver usartGuestDueNs().
    uint64_t rxEndNs = 0;       // o fim do quadro que chega, ou do ultimo
    uint64_t rxGuestNs = 0;     // a ultima parada do guest por esta recepcao
    bool rxUnseen = false;      // ha' byte completo depois dela
    bool rxRecent = false;      // a linha ainda pode trazer o proximo quadro da rajada
    // Quanto um byte recebido pode esperar pelo guest numa rajada. 0: chega no fim do quadro, o que precisa um chip com
    // um registrador de recepcao so' (STM32, AVR: dois bytes juntos virariam um overrun que nao houve). Um chip com FIFO
    // pode juntar varios, abaixo do timeout dela.
    uint64_t rxBatchNs = 0;
    // Bytes que entram sem fio (o monitor serial do usuario), um por quadro no baud de agora: um chip sem FIFO nao
    // teria onde por varios de uma vez (usartQueuePacedRx). O primeiro espera LSDN_GUEST_MAX_LEAD_NS: o programa ja' pode
    // ter corrido esse tanto a' frente do circuito, e dois quadros no passado dele chegariam juntos.
    std::deque<uint8_t> rxPaced;
    uint64_t rxPacedDueNs = 0;
    bool rxPacing = false; // rxPacedDueNs vale
    // Monitor fora da banda (ver `drainMonitorByte`/`kUsartMonitorCap` acima) -- byte-exato, tocado
    // só quando um frame COMPLETA (TX) ou é ACEITO com stop bit válido (RX), nunca bit a bit.
    // Independente de `txFifo`/`rxFifo`: sobrevive ao dreno do hardware, existe só pra "Abrir
    // monitor serial" ler passivamente sem afetar o firmware.
    std::deque<uint8_t> txMonitor;
    std::deque<uint8_t> rxMonitor;
    // Consumidor independente para um receptor UART ligado diretamente ao pino dedicado TX.
    // Nunca compartilhar com txMonitor: LasecPlot e "Abrir monitor serial" podem ficar abertos
    // simultaneamente sem um drenar os bytes do outro.
    std::deque<uint8_t> txWireTap;
    uint32_t txMonitorDropped = 0;
    uint32_t rxMonitorDropped = 0;
    uint32_t txWireTapDropped = 0;
    // A entrega do byte (ver UartFrameOut). No transmissor: o TX sai por um pino ligado so' a receptores de MCU, e cada quadro
    // vai para txFramesOut. No receptor: os quadros que ele ja' entregou adiantados ao guest (o fim e o valor, como em rxFifo),
    // em rxTimed ate' sairem para o QEMU e em rxPredicted ate' o decodificador de verdade chegar ao fim deles pelas bordas -- ai'
    // ele confere em vez de entregar de novo; um que nao bate conta em rxPredictMismatches.
    bool txLinked = false;
    std::deque<UartFrameOut> txFramesOut;
    std::deque<std::pair<uint64_t, uint16_t>> rxTimed;
    std::deque<std::pair<uint64_t, uint16_t>> rxPredicted;
    uint32_t rxPredictMismatches = 0;
};

inline void pushMonitorByte(std::deque<uint8_t>& monitor, uint32_t& dropped, uint8_t byte) {
    if (monitor.size() >= kUartMonitorCap) {
        monitor.pop_front();
        ++dropped;
    }
    monitor.push_back(byte);
}

/* Ate' onde o guest pode correr sem passar de um byte recebido: o fim do quadro que esta' chegando e, numa rajada,
 * rxBatchNs depois da ultima parada -- o byte espera menos que o timeout da FIFO, e uma linha a 921600 baud nao
 * para o guest 90 mil vezes por segundo. Entre dois quadros vale mais um quadro de linha parada: sem isso o guest
 * corria ate' o proximo horizonte (5 ms) na pausa do stop bit, e o resto da rajada chegava esse tanto atrasado. */
inline uint64_t usartFrameNs(const UartWire& usart) {
    return usart.bitPeriodNs * (3u + usart.dataBits);
}

// A entrega do byte: o quadro que o decodificador fecha em `endNs` e' o que o guest ja' recebeu adiantado -- o fim a menos de meio
// bit do previsto (o circuito pode atrasar a borda um pouco).
inline bool usartPredictedAt(const UartWire& usart, uint64_t endNs) {
    if (usart.rxPredicted.empty()) return false;
    const uint64_t atNs = usart.rxPredicted.front().first, toleranceNs = usart.bitPeriodNs / 2u;
    return atNs + toleranceNs >= endNs && endNs + toleranceNs >= atNs;
}

inline uint64_t usartGuestDueNs(const UartWire& usart) {
    if (!usart.rxPaced.empty() && usart.rxPacing && usart.rxPhase == UartRxPhase::Idle && !usart.rxUnseen) return usart.rxPacedDueNs;
    // Um quadro que o guest ja' tem, com a hora marcada (a entrega do byte), nao precisa de parada: o teto pelos outros MCUs
    // (get_peer_lookahead_ns) segura o guest antes do fim de qualquer quadro que ainda nao chegou assim.
    const bool inFlight = usart.rxPhase != UartRxPhase::Idle;
    const bool predicted = inFlight && usartPredictedAt(usart, usart.rxEndNs);
    if ((inFlight && !predicted) || usart.rxUnseen) return std::max(usart.rxEndNs, usart.rxGuestNs + usart.rxBatchNs);
    if (predicted) return LSDN_QEMU_MODULE_NO_WAKEUP;
    return usart.rxRecent ? usart.rxEndNs + usartFrameNs(usart) : LSDN_QEMU_MODULE_NO_WAKEUP;
}

inline uint64_t nextUsartWakeupDelayNs(const UartWire& usart, uint64_t nowNs) {
    uint64_t dueNs = usart.txDueNs < usart.rxDueNs ? usart.txDueNs : usart.rxDueNs;
    if (!usart.rxPaced.empty() && usart.rxPhase == UartRxPhase::Idle) dueNs = std::min(dueNs, usart.rxPacing ? usart.rxPacedDueNs : nowNs);
    return delayUntilNs(dueNs, nowNs);
}

inline void usartSetTxLevel(UartWire& usart, bool logical) {
    const bool inverted = usart.txBreakRational ? usart.txBreakInverted
        : usart.txSignalActive ? usart.txSignal.format.inverted : usart.txInv;
    usart.txLevel = logical != inverted;
}

inline uint64_t usartCeilNs(LqTime ps) {
    return static_cast<uint64_t>(ps / 1000 + (ps % 1000 != 0));
}

inline uint64_t usartClockEdgeNs(const LqClock& clock, uint64_t halfBits) {
    LqTime ps;
    if (!lq_clock_edge(&clock, halfBits, &ps)) std::abort();
    return usartCeilNs(ps);
}

inline void usartInitClock(LqClock& clock, const UartWire& usart, uint64_t nowNs) {
    if (nowNs >= static_cast<uint64_t>(LQ_TIME_NEVER / 1000) ||
        !lq_clock_init_ratio(&clock, static_cast<LqTime>(nowNs * 1000), usart.halfPeriodNum, usart.halfPeriodDen)) std::abort();
}

inline void usartPrepareTxClock(UartWire& usart, uint64_t nowNs) {
    if (!usart.txClockValid || usart.txClock.period_num != usart.halfPeriodNum ||
        usart.txClock.hz != usart.halfPeriodDen || usartClockEdgeNs(usart.txClock, 0) != nowNs)
        usartInitClock(usart.txClock, usart, nowNs);
}

inline void usartPrepareSignal(UartWire& usart, uint16_t data, uint64_t nowNs) {
    usart.txBreakRational = false;
    usart.txSignalActive = usart.halfPeriodNum != 0;
    if (!usart.txSignalActive) { usart.txClockValid = false; return; }
    usartPrepareTxClock(usart, nowNs);
    const LqUartFormat format{usart.dataBits,
        usart.parityEn ? (usart.parityOdd ? LQ_UART_ODD : LQ_UART_EVEN) : LQ_UART_NONE,
        usart.stopHalfBits, usart.txInv};
    if (usart.dlBits || !lq_uart_frame_build(&usart.txSignal, &usart.txClock, data, format)) std::abort();
    usart.txClockValid = true;
}

inline uint64_t usartStopNs(const UartWire& usart) {
    return usart.bitPeriodNs * usart.dlBits + usart.bitPeriodNs * usart.stopHalfBits / 2u;
}

// O bit que comeca agora e os seguintes iguais a ele saem de uma vez: o proximo prazo e' a proxima mudanca da linha.
inline void usartHoldTxBits(UartWire& usart, bool level, uint64_t nowNs) {
    uint64_t heldNs = usart.bitPeriodNs;
    while (usart.txBitIndex < usart.txTotalBits && (((usart.txFrame >> usart.txBitIndex) & 1u) != 0) == level) {
        ++usart.txBitIndex;
        heldNs += usart.bitPeriodNs;
    }
    if (level && usart.txBitIndex == usart.txTotalBits) { // e o stop
        ++usart.txBitIndex;
        heldNs += usart.txStopNs;
    }
    if (usart.txSignalActive) {
        usart.txDueNs = usart.txBitIndex > usart.txTotalBits ? usartCeilNs(usart.txSignal.end)
            : usartClockEdgeNs(usart.txSignal.origin, usart.txBitIndex * 2u);
        return;
    }
    usart.txDueNs = addDelayNs(nowNs, heldNs);
}

inline void usartRecordFrame(UartWire& usart, uint64_t nowNs, uint16_t bits, uint8_t totalBits, uint64_t stopNs) {
    // ABI 3.13 only carries integer-ns bit periods. Rational frames continue
    // through the circuit edges until the compact transport carries phase too.
    if (usart.txSignalActive || usart.txBreakRational) return;
    if (!usart.txLinked) return;
    if (usart.txFramesOut.size() >= 64) usart.txFramesOut.pop_front(); // ninguem drenou: o Core nao usa a ligacao
    usart.txFramesOut.push_back({nowNs, usart.bitPeriodNs, stopNs, bits, totalBits, usart.txInv});
}

inline void usartStartTx(UartWire& usart, uint64_t nowNs) {
    if (usart.txActive || usart.txFifo.empty()) return;

    const uint16_t data = static_cast<uint16_t>(usart.txFifo.front() & ((1u << usart.dataBits) - 1u));
    usart.txFifo.pop_front();

    // bit 0 = start, [1..dataBits] = dado, depois a paridade (par: o total de uns par).
    usart.txFrame = static_cast<uint16_t>(uint16_t(data) << 1u);
    if (usart.parityEn) {
        const bool odd = (std::bitset<9>(data).count() & 1u) != 0;
        if (odd != usart.parityOdd) usart.txFrame |= static_cast<uint16_t>(1u << (1u + usart.dataBits));
    }
    usart.txTotalBits = static_cast<uint8_t>(1u + usart.dataBits + (usart.parityEn ? 1u : 0u));
    usartPrepareSignal(usart, data, nowNs);
    if (usart.txSignalActive) {
        usart.txFrame = usart.txSignal.bits;
        usart.txTotalBits = static_cast<uint8_t>(usart.txSignal.slots);
    }
    usart.txStopNs = usartStopNs(usart);
    usart.txBitIndex = 0;
    usart.txActive = true;
    usartRecordFrame(usart, nowNs, usart.txFrame, usart.txTotalBits, usart.txStopNs);
    usart.txFrameSilent = usart.txSilentFramesAllowed;
    if (usart.txFrameSilent) {
        // Nenhum pino que carrega este TX tem observador de bordas: a linha fica em repouso e o
        // frame inteiro vira um unico prazo, o mesmo instante do caminho bit-a-bit abaixo.
        usartSetTxLevel(usart, true);
        usart.txBitIndex = static_cast<uint8_t>(usart.txTotalBits + 1u);
        usart.txDueNs = usart.txSignalActive ? usartCeilNs(usart.txSignal.end)
            : addDelayNs(nowNs, usart.bitPeriodNs * usart.txTotalBits + usart.txStopNs);
        return;
    }
    usartSetTxLevel(usart, false); // start bit
    usart.txBitIndex = 1;
    usartHoldTxBits(usart, false, nowNs);
}

inline void usartStartBreak(UartWire& usart, uint64_t nowNs) {
    usart.txSignalActive = false;
    usart.txBreakRational = usart.halfPeriodNum != 0;
    usart.txBreakInverted = usart.txInv;
    if (usart.txBreakRational) {
        usartPrepareTxClock(usart, nowNs);
        if (!lq_clock_advance(&usart.txClock, usart.txBreakBits * 2u)) std::abort();
        usart.txClockValid = true;
    } else usart.txClockValid = false;
    usartRecordFrame(usart, nowNs, 0, usart.txBreakBits, 0); // a linha em 0 por txBreakBits bits
    usart.txActive = true;
    usart.txBreaking = true;
    usart.txFrameSilent = false;
    usartSetTxLevel(usart, false);
    usart.txDueNs = usart.txBreakRational ? usartClockEdgeNs(usart.txClock, 0)
        : addDelayNs(nowNs, usart.bitPeriodNs * usart.txBreakBits);
}

// Um quadro em repouso: a linha alta pelo tempo de um quadro inteiro, com o formato de agora (o STM32 ao ligar o TE).
inline void usartStartIdle(UartWire& usart, uint64_t nowNs) {
    if (usart.txActive) return;
    usartPrepareSignal(usart, 0, nowNs);
    usart.txActive = true;
    usart.txIdling = true;
    usart.txFrameSilent = false;
    usartSetTxLevel(usart, true);
    usart.txDueNs = usart.txSignalActive ? usartCeilNs(usart.txSignal.end)
        : addDelayNs(nowNs, usart.bitPeriodNs * (1u + usart.dataBits + (usart.parityEn ? 1u : 0u)) + usartStopNs(usart));
}

inline void usartAdvanceTx(UartWire& usart, uint64_t nowNs) {
    if ((usart.txSignalActive || usart.txBreakRational) && usart.txDueNs != LSDN_QEMU_MODULE_NO_WAKEUP && usart.txDueNs <= nowNs)
        nowNs = usart.txDueNs; // late dispatch cannot move the virtual waveform
    usart.txDueNs = LSDN_QEMU_MODULE_NO_WAKEUP;
    if (!usart.txActive) {
        usartStartTx(usart, nowNs);
        return;
    }
    if (usart.txBreaking) {
        usartSetTxLevel(usart, true);
        usart.txBreaking = false;
        usart.txBreakRational = false;
        usart.txActive = false;
        usartStartTx(usart, nowNs);
        return;
    }
    if (usart.txIdling) {
        usart.txIdling = false;
        usart.txActive = false;
        usartStartTx(usart, nowNs);
        return;
    }

    if (usart.txBitIndex < usart.txTotalBits) { // dado e paridade
        const bool level = ((usart.txFrame >> usart.txBitIndex) & 1u) != 0;
        usartSetTxLevel(usart, level);
        ++usart.txBitIndex;
        usartHoldTxBits(usart, level, nowNs);
        return;
    }
    if (usart.txBitIndex == usart.txTotalBits) { // o stop, um intervalo so'
        usartSetTxLevel(usart, true);
        ++usart.txBitIndex;
        usart.txDueNs = usart.txSignalActive ? usartCeilNs(usart.txSignal.end) : addDelayNs(nowNs, usart.txStopNs);
        return;
    }

    // Frame completo -- extrai o byte de volta de `txFrame` (bit 0 = start, bits [1..dataBits] = dado)
    // ANTES de `usartStartTx` reciclar `txFrame` pro próximo byte da fila.
    const uint8_t sentByte = usart.txSignalActive ? static_cast<uint8_t>(usart.txSignal.data)
        : static_cast<uint8_t>((usart.txFrame >> 1) & ((1u << usart.dataBits) - 1u));
    pushMonitorByte(usart.txMonitor, usart.txMonitorDropped, sentByte);
    pushMonitorByte(usart.txWireTap, usart.txWireTapDropped, sentByte);

    usart.txActive = false;
    usart.txFrameSilent = false;
    usartSetTxLevel(usart, true);
    if (usart.txFifo.empty() && usart.txBreakArmed) usartStartBreak(usart, nowNs);
    else usartStartTx(usart, nowNs);
}

// Quando o meio do stop chega, contado da proxima amostra.
inline uint64_t usartRxStopSampleNs(const UartWire& usart) {
    const uint32_t parity = usart.parityEn ? 1u : 0u;
    const uint32_t left = usart.rxPhase == UartRxPhase::Start    ? 1u + usart.dataBits + parity
                          : usart.rxPhase == UartRxPhase::Data   ? usart.dataBits - std::min(usart.rxBitIndex, usart.dataBits) + parity
                          : usart.rxPhase == UartRxPhase::Parity ? 1u
                                                                 : 0u;
    return usart.rxRational ? usartClockEdgeNs(usart.rxSampleClock, left * 2u)
        : addDelayNs(usart.rxSampleNs, usart.bitPeriodNs * left);
}

inline void usartStartRx(UartWire& usart, uint64_t nowNs) {
    usart.rxPhase = UartRxPhase::Start;
    usart.rxBitIndex = 0;
    usart.rxShift = 0;
    usart.rxOnes = 0;
    usart.rxErrors = 0;
    usart.rxRational = usart.halfPeriodNum != 0;
    if (usart.rxRational) {
        usartInitClock(usart.rxSampleClock, usart, nowNs);
        if (!lq_clock_advance(&usart.rxSampleClock, 1)) std::abort();
        usart.rxSampleNs = usartClockEdgeNs(usart.rxSampleClock, 0);
    } else usart.rxSampleNs = addDelayNs(nowNs, usart.bitPeriodNs / 2u);
    usart.rxDueNs = usart.rxEndNs = usartRxStopSampleNs(usart);
}

// A amostra de rxSampleNs, com o nivel da linha naquele instante.
inline void usartSampleRxBit(UartWire& usart) {
    const uint64_t sampleNs = usart.rxSampleNs;
    if (usart.rxRational) {
        if (!lq_clock_advance(&usart.rxSampleClock, 2)) std::abort();
        usart.rxSampleNs = usartClockEdgeNs(usart.rxSampleClock, 0);
    } else usart.rxSampleNs = addDelayNs(sampleNs, usart.bitPeriodNs);

    switch (usart.rxPhase) {
        case UartRxPhase::Start:
            usart.rxPhase = usart.rxLevel ? UartRxPhase::Idle : UartRxPhase::Data;
            usart.rxBitIndex = 0;
            return;

        case UartRxPhase::Data:
            if (usart.rxLevel) {
                if (usart.rxBitIndex < 9) usart.rxShift |= static_cast<uint16_t>(1u << usart.rxBitIndex);
                ++usart.rxOnes;
            }
            ++usart.rxBitIndex;
            if (usart.rxBitIndex >= usart.dataBits) usart.rxPhase = usart.parityEn ? UartRxPhase::Parity : UartRxPhase::Stop;
            return;

        case UartRxPhase::Parity:
            // Par: o total de uns (dado + paridade) par; impar: impar.
            if (((usart.rxOnes + (usart.rxLevel ? 1u : 0u)) & 1u) != (usart.parityOdd ? 1u : 0u)) usart.rxErrors |= kUartRxParityErr;
            usart.rxPhase = UartRxPhase::Stop;
            return;

        case UartRxPhase::Stop: {
            // O primeiro stop no meio dele: em baixo, erro de quadro (e break com tudo em zero). O byte vai
            // ao FIFO assim mesmo, como no chip. O monitor independe da capacidade do FIFO de hardware --
            // "Abrir monitor serial" precisa ver todo byte que chegou no pino.
            if (!usart.rxLevel) usart.rxErrors |= usart.rxOnes == 0 ? (kUartRxFrameErr | kUartRxBreak) : kUartRxFrameErr;
            if (usart.rxErrors == 0) pushMonitorByte(usart.rxMonitor, usart.rxMonitorDropped, static_cast<uint8_t>(usart.rxShift));
            const uint16_t value = static_cast<uint16_t>((usart.rxShift & 0xFFu) | usart.rxErrors | ((usart.rxShift & 0x100u) ? kUartRxBit8 : 0u));
            usart.rxPhase = UartRxPhase::Idle;
            usart.rxEndNs = sampleNs;
            // A entrega do byte: um quadro que o guest ja' recebeu adiantado so' se confere (os que ficaram para tras nao vieram)
            while (!usart.rxPredicted.empty() && usart.rxPredicted.front().first + usart.bitPeriodNs / 2u < sampleNs) {
                usart.rxPredicted.pop_front();
                ++usart.rxPredictMismatches;
            }
            if (usartPredictedAt(usart, sampleNs)) {
                const bool same = usart.rxPredicted.front().second == value;
                usart.rxPredicted.pop_front();
                if (same) return;
                ++usart.rxPredictMismatches;
            }
            if (usart.rxFifo.size() < 128) usart.rxFifo.push_back(value);
            usart.rxUnseen = usart.rxRecent = true;
            return;
        }

        case UartRxPhase::Idle:
        default: return;
    }
}

// As amostras que ja' passaram, com o nivel (e o formato) que a linha tinha ate' agora. Uma no proprio instante em que a
// linha muda ve o nivel novo.
inline void usartSampleRxUntil(UartWire& usart, uint64_t nowNs) {
    while (usart.rxPhase != UartRxPhase::Idle && usart.rxSampleNs <= nowNs) usartSampleRxBit(usart);
    usart.rxDueNs = usart.rxPhase == UartRxPhase::Idle ? LSDN_QEMU_MODULE_NO_WAKEUP : usartRxStopSampleNs(usart);
}

// `level`: o nivel no pino; a UART ve o logico (RXD_INV).
inline void usartSetRxLevel(UartWire& usart, bool level, uint64_t nowNs) {
    const bool previousLevel = usart.rxLevel, logical = level != usart.rxInv;
    if (logical == previousLevel) return;
    if (nowNs > 0) usartSampleRxUntil(usart, nowNs - 1);
    usart.rxLevel = logical;
    if (previousLevel && usart.rxPhase == UartRxPhase::Idle) usartStartRx(usart, nowNs);
}

/* A entrega do byte: o que `usart`, como esta' agora, receberia de `frame` se as transicoes dele chegassem pelo fio e nada mais
 * mexesse na linha -- a mesma maquina de estados (usartSetRxLevel, usartSampleRxUntil) numa copia so' com os campos da recepcao.
 * Devolve quantos quadros foram previstos (0 ou 1), postos em rxTimed (para o guest) e em rxPredicted (para conferir). Na hora do
 * inicio do quadro: a linha tem de estar em repouso. */
inline size_t usartPredictRx(UartWire& usart, const UartFrameOut& frame) {
    if (usart.halfPeriodNum) return 0; // integer-period transport cannot predict this receiver
    if (frame.totalBits == 0 || frame.totalBits > 16 || frame.bitPeriodNs == 0 || usart.bitPeriodNs == 0) return 0;
    if (usart.rxTimed.size() >= 128 || usart.rxPredicted.size() >= 128) return 0;
    // Em repouso; ou o start deste mesmo quadro ja' chegou pelo fio, neste instante.
    const bool idle = usart.rxPhase == UartRxPhase::Idle && usart.rxLevel;
    const bool started = usart.rxPhase == UartRxPhase::Start && usart.rxSampleNs == addDelayNs(frame.startNs, usart.bitPeriodNs / 2u);
    if (!idle && !started) return 0;
    UartWire copy;
    copy.rxLevel = true;
    copy.rxInv = usart.rxInv;
    copy.dataBits = usart.dataBits;
    copy.parityEn = usart.parityEn;
    copy.parityOdd = usart.parityOdd;
    copy.stopHalfBits = usart.stopHalfBits;
    copy.dlBits = usart.dlBits;
    copy.bitPeriodNs = usart.bitPeriodNs;
    for (uint32_t i = 0; i < frame.totalBits; ++i) {
        const bool logical = ((frame.bits >> i) & 1u) != 0;
        usartSetRxLevel(copy, logical != frame.inverted, frame.startNs + frame.bitPeriodNs * i); // o nivel no pino
    }
    // Depois do quadro, a linha em repouso ate' o fim do stop -- e ali pode comecar outro: o receptor tem de fechar este antes.
    const uint64_t stopStartNs = frame.startNs + frame.bitPeriodNs * frame.totalBits;
    usartSetRxLevel(copy, !frame.inverted, stopStartNs);
    usartSampleRxUntil(copy, stopStartNs + frame.stopNs);
    if (copy.rxPhase != UartRxPhase::Idle || copy.rxFifo.size() != 1) return 0;
    usart.rxTimed.emplace_back(copy.rxEndNs, copy.rxFifo.front());
    usart.rxPredicted.emplace_back(copy.rxEndNs, copy.rxFifo.front());
    return 1;
}

// Poe bytes na fila do monitor: cada um chega ao guest como um quadro recebido, no ritmo do baud.
inline size_t usartQueuePacedRx(UartWire& usart, const uint8_t* bytes, size_t count) {
    const size_t room = kUartMonitorCap - std::min(kUartMonitorCap, usart.rxPaced.size());
    const size_t accepted = std::min(count, room);
    if (usart.rxPaced.empty()) { usart.rxPacing = false; usart.rxPacedClockValid = false; }
    usart.rxPaced.insert(usart.rxPaced.end(), bytes, bytes + accepted);
    return accepted;
}

inline void usartNextRationalPacedRx(UartWire& usart, uint64_t nowNs) {
    if (!usart.rxPacedClockValid)
        usartInitClock(usart.rxPacedClock, usart, usart.rxPacedDueNs);
    else if (usart.rxPacedClock.period_num != usart.halfPeriodNum || usart.rxPacedClock.hz != usart.halfPeriodDen)
        usartInitClock(usart.rxPacedClock, usart, nowNs); // explicit divider change discards the old phase
    const uint64_t ticks = 2u * (1u + usart.dataBits + (usart.parityEn ? 1u : 0u) + usart.dlBits) + usart.stopHalfBits;
    if (!lq_clock_advance(&usart.rxPacedClock, ticks)) std::abort();
    // After a long stall do not emit a burst of overdue bytes at one guest
    // instant. Start a new cadence; bytes stay queued, without loss/reordering.
    if (usartClockEdgeNs(usart.rxPacedClock, 0) <= nowNs) {
        usartInitClock(usart.rxPacedClock, usart, nowNs);
        if (!lq_clock_advance(&usart.rxPacedClock, ticks)) std::abort();
    }
    usart.rxPacedClockValid = true;
    usart.rxPacedDueNs = usartClockEdgeNs(usart.rxPacedClock, 0);
}

inline void usartAdvancePacedRx(UartWire& usart, uint64_t nowNs) {
    if (usart.rxPaced.empty() || usart.rxPhase != UartRxPhase::Idle) return;
    if (!usart.rxPacing) {
        usart.rxPacing = true;
        usart.rxPacedClockValid = false;
        usart.rxPacedDueNs = addDelayNs(nowNs, LSDN_GUEST_MAX_LEAD_NS);
    }
    if (usart.rxPacedDueNs > nowNs) return;
    if (usart.halfPeriodNum && usart.rxFifo.size() >= 128) {
        usartNextRationalPacedRx(usart, nowNs); // backpressure: no unbounded FIFO and no dropped monitor byte
        return;
    }
    const uint8_t byte = usart.rxPaced.front();
    usart.rxPaced.pop_front();
    usart.rxFifo.push_back(byte);
    pushMonitorByte(usart.rxMonitor, usart.rxMonitorDropped, byte);
    if (usart.halfPeriodNum) usartNextRationalPacedRx(usart, nowNs);
    else {
        usart.rxPacedClockValid = false;
        usart.rxPacedDueNs = addDelayNs(nowNs, usart.bitPeriodNs * (1u + usart.dataBits + (usart.parityEn ? 1u : 0u)) + usartStopNs(usart));
    }
}

inline void usartAdvanceDueWork(UartWire& usart, uint64_t nowNs) {
    struct GuestStop { // depois do que vence agora: o byte que termina neste instante conta nesta parada
        UartWire& usart;
        uint64_t nowNs;
        ~GuestStop() {
            if (usartGuestDueNs(usart) > nowNs) return;
            if (usart.rxPhase == UartRxPhase::Idle && !usart.rxUnseen) usart.rxRecent = false;
            usart.rxUnseen = false;
            usart.rxGuestNs = nowNs;
        }
    } const guestStop{usart, nowNs};
    usartAdvancePacedRx(usart, nowNs);
    for (uint8_t guard = 0; guard < 4; ++guard) {
        bool advanced = false;
        if (usart.txDueNs != LSDN_QEMU_MODULE_NO_WAKEUP && usart.txDueNs <= nowNs) {
            usartAdvanceTx(usart, nowNs);
            advanced = true;
        }
        if (usart.rxDueNs != LSDN_QEMU_MODULE_NO_WAKEUP && usart.rxDueNs <= nowNs) {
            usartSampleRxUntil(usart, nowNs);
            advanced = true;
        }
        if (!advanced) return;
    }
}

} // namespace lasecsimul::adapter
