// Os componentes que qualquer adaptador de MCU usa (core/include/lasecsimul/adapter), sem chip e sem QEMU.
#include "lasecsimul/adapter/AdcStream.hpp"
#include "lasecsimul/adapter/CapacitanceProbe.hpp"
#include "lasecsimul/adapter/VirtualSerial.hpp"
#include "lasecsimul/adapter/UartWire.hpp"

#include <cmath>
#include <cstdio>
#include <string>

using namespace lasecsimul::adapter;

static int failures = 0;

static void check(bool ok, const std::string& what) {
    std::printf("  %s: %s\n", ok ? "OK" : "FALHOU", what.c_str());
    if (!ok) ++failures;
}

/** Um pino com um capacitor e um resistor para o terra, resolvido a mao entre um instante e outro da sonda. */
static double measure(double farads, double ohmsToGround, double startVolts = 0.0) {
    CapacitanceProbe<3> probe;
    double volts = startVolts;
    uint64_t now = 1000;
    probe.start(0b010, 7, now);
    while (probe.measuring()) {
        const uint64_t due = probe.dueNs();
        const auto& drive = probe.drive(1);
        const double source = drive.active ? 1.0 / drive.ohms : 0.0, load = 1.0 / ohmsToGround;
        const double end = source * drive.volts / (source + load);
        volts = farads > 0.0 ? end + (volts - end) * std::exp(-static_cast<double>(due - now) * 1e-9 * (source + load) / farads) : end;
        now = due;
        probe.advance(now, [&](uint32_t) { return volts; });
    }
    if (probe.doneSeq() != 7 || probe.drive(1).active || probe.drive(0).active) return -1.0;
    return probe.tenthsPf(1) / 10.0;
}

static void testCapacitance() {
    std::puts("Capacitancia de um pino");
    const auto near = [](double picofarads, double expected, double tolerance = 0.02) {
        return std::abs(picofarads - expected) <= 0.1 + expected * tolerance;
    };
    check(near(measure(0.0, 1e7), 0.0), "pino solto: nada");
    for (const double picofarads : {1.0, 10.0, 100.0, 1000.0}) {
        check(near(measure(picofarads * 1e-12, 1e7), picofarads), std::to_string(picofarads) + " pF com a fuga de 10 MOhm");
        // Fora do repouso a corrente da fuga (1/10 da sonda) entra na conta.
        check(near(measure(picofarads * 1e-12, 1e7, 3.3), picofarads, 0.11), std::to_string(picofarads) + " pF ainda carregado a 3,3 V");
    }
    check(measure(10e-12, 1000.0) > 6553.0, "segurado pelo circuito: enorme");
}

static void testAdcStream() {
    std::puts("ADC continuo");
    AdcStream stream;
    const uint8_t pins[]{4, 9};
    // 44100 Hz: 10^9 / 44100 nao e' inteiro; depois de um segundo nao pode haver deriva.
    stream.start(500, 1'000'000'000, 44100, pins, 2);
    check(stream.dueNs() == 500 && !stream.pending(), "a primeira amostra e' em t0");
    uint64_t samples = 0, last = 0;
    bool right = true;
    while (stream.dueNs() < 1'000'000'500) {
        last = stream.dueNs();
        stream.advance(last, [](uint32_t pin) { return pin == 4 ? 1.0 : 2.5; });
        ++samples;
    }
    check(samples == 44100 && stream.dueNs() == 1'000'000'500, "44100 amostras em um segundo exato");
    uint64_t read = 0;
    while (const uint64_t batch = stream.popBatch()) {
        const unsigned count = static_cast<unsigned>(batch >> 48) & 7u;
        for (unsigned i = 0; i < count; ++i, ++read) right = right && ((batch >> (16 * i)) & 0xFFFF) == (read % 2 ? 25000u : 10000u);
    }
    check(read == samples && right, "os pinos em ciclo, na ordem, em 0,1 mV");
    stream.stop();
    check(stream.dueNs() == AdcStream::kNever && !stream.pending(), "parado nao acorda ninguem");
}

static void testVirtualSerial() {
    std::puts("Serial sem pinos");
    VirtualSerial serial;
    const std::string text = "ola pelo USB";
    for (size_t at = 0; at < text.size(); at += 7) {
        serial.fromGuest(VirtualSerial::packTx(reinterpret_cast<const uint8_t*>(text.data()) + at, static_cast<unsigned>(text.size() - at)));
    }
    std::string seen;
    for (uint8_t byte; serial.drainMonitor(true, byte);) seen += static_cast<char>(byte);
    check(seen == text, "o que o firmware manda chega inteiro ao monitor");
    const uint8_t reply[]{'o', 'k', 0};
    check(serial.inject(reply, 3) == 3 && serial.pendingRx().size() == 3 && serial.pendingRx()[2] == 0, "o que o monitor manda vai ao firmware");
    const std::string flood(VirtualSerial::kRxLimit, 'x');
    check(serial.inject(reinterpret_cast<const uint8_t*>(flood.data()), flood.size()) == flood.size() - 3, "fila cheia: devolve quantos couberam");
}


// Compara a entrega antecipada com as bordas reais, inclusive paridade, nono bit e inversao.
static void testUartPrediction() {
    bool all = true;
    for (uint8_t bits : {uint8_t(8), uint8_t(9)})
    for (bool parity : {false, true})
    for (bool odd : {false, true})
    for (bool inverted : {false, true})
    for (uint16_t byte : {uint16_t(0), uint16_t(0x55), uint16_t(0xaa), uint16_t(0xff), uint16_t(0x100), uint16_t(0x1ff)}) {
        UartWire tx, rx;
        tx.dataBits = rx.dataBits = bits;
        tx.parityEn = rx.parityEn = parity;
        tx.parityOdd = rx.parityOdd = odd;
        tx.txInv = rx.rxInv = inverted;
        tx.txLinked = true;
        tx.txFifo.push_back(byte);
        usartStartTx(tx, 1000);
        const auto frame = tx.txFramesOut.front();
        all &= usartPredictRx(rx, frame) == 1 && rx.rxTimed.size() == 1;
        const auto expected = rx.rxTimed.front();
        all &= expected.first == 1000 + tx.bitPeriodNs * (bits + (parity ? 1u : 0u) + 1u) + tx.bitPeriodNs / 2;
        all &= expected.second == ((byte & 0xffu) | ((bits == 9 && (byte & 0x100u)) ? kUartRxBit8 : 0));
        for (uint32_t i = 0; i < frame.totalBits; ++i)
            usartSetRxLevel(rx, (((frame.bits >> i) & 1u) != 0) != inverted, frame.startNs + frame.bitPeriodNs * i);
        usartSetRxLevel(rx, !inverted, frame.startNs + frame.bitPeriodNs * frame.totalBits);
        all &= usartGuestDueNs(rx) == LSDN_QEMU_MODULE_NO_WAKEUP;
        usartSampleRxUntil(rx, frame.startNs + frame.bitPeriodNs * frame.totalBits + frame.stopNs);
        all &= rx.rxFifo.empty() && rx.rxPredicted.empty() && rx.rxPredictMismatches == 0;
    }
    check(all, "UART: entrega prevista coincide com as bordas, sem duplicar o byte (96 formatos/dados)");
    UartWire rx;
    UartFrameOut invalid{1000, 0, 1000, 0, 9, false};
    check(usartPredictRx(rx, invalid) == 0 && rx.rxTimed.empty(), "UART: periodo invalido nao publica byte");
    invalid.bitPeriodNs = rx.bitPeriodNs;
    invalid.totalBits = 17;
    check(usartPredictRx(rx, invalid) == 0 && rx.rxTimed.empty(), "UART: quadro grande demais nao publica byte");
    invalid.totalBits = 9;
    rx.rxTimed.resize(128);
    check(usartPredictRx(rx, invalid) == 0 && rx.rxPredicted.empty(), "UART: fila cheia conserva o caminho pelas bordas");
    rx.rxTimed.clear();
    rx.rxPhase = UartRxPhase::Data;
    check(usartPredictRx(rx, invalid) == 0 && rx.rxTimed.empty(), "UART: receptor ocupado continua pelas bordas");
}

static void testRationalUartWire() {
    std::puts("UART rational wire");
    bool correct = true;
    // Exact bit period 60,750,000 / 7 ps, unlike the previous 8678 ns.
    // Compare physical transitions, the silent frame, and RX midpoint samples.
    for (uint8_t bits : {uint8_t(7), uint8_t(8), uint8_t(9)})
    for (unsigned parity = 0; parity < 3; ++parity)
    for (uint8_t stops : {uint8_t(2), uint8_t(3), uint8_t(4)})
    for (bool inverted : {false, true}) {
        UartWire tx, silent, rx;
        for (UartWire* wire : {&tx, &silent, &rx}) {
            wire->halfPeriodNum = 30'375'000;
            wire->halfPeriodDen = 7;
            wire->dataBits = bits;
            wire->parityEn = parity != 0;
            wire->parityOdd = parity == 2;
            wire->stopHalfBits = stops;
            wire->bitPeriodNs = 8678;
        }
        tx.txInv = silent.txInv = rx.rxInv = inverted;
        rx.rxLevel = true;
        silent.txSilentFramesAllowed = true;
        tx.txLinked = true; // old integer-period ABI must not publish this frame
        for (unsigned byte = 0; byte < 512; ++byte) {
            const uint64_t origin = byte == 0 ? 123 : tx.txDueNs;
            tx.txFifo.push_back(static_cast<uint16_t>(byte));
            silent.txFifo.push_back(static_cast<uint16_t>(byte));
            usartStartTx(tx, origin);
            usartStartTx(silent, origin);
            correct &= tx.txFramesOut.empty();
            usartSetRxLevel(rx, tx.txLevel, origin);
            const uint64_t completeNs = silent.txDueNs;
            uint64_t now = origin;
            unsigned guard = 0;
            while (tx.txActive && guard++ < 32) {
                now = std::min(tx.txDueNs, rx.rxDueNs);
                if (tx.txDueNs <= now) {
                    // Save the real completion before it is cleared to NEVER.
                    const uint64_t due = tx.txDueNs;
                    usartAdvanceTx(tx, due);
                    usartSetRxLevel(rx, tx.txLevel, due);
                }
                if (rx.rxDueNs <= now) usartSampleRxUntil(rx, now);
            }
            correct &= !tx.txActive && now == completeNs && guard < 32;
            usartAdvanceTx(silent, completeNs);
            correct &= !silent.txActive && lq_clock_compare(&tx.txClock, &silent.txClock) == 0;
            correct &= rx.rxFifo.size() == 1 && rx.rxPhase == UartRxPhase::Idle;
            const uint64_t sampleTicks = 2 * (1u + bits + (parity != 0)) + 1;
            const uint64_t sampleNs = origin + (sampleTicks * 30'375'000 + 6999) / 7000;
            correct &= rx.rxEndNs == sampleNs;
            if (!rx.rxFifo.empty()) {
                const uint16_t data = static_cast<uint16_t>(byte & ((1u << bits) - 1));
                const uint16_t expected = static_cast<uint16_t>((data & 255) | ((data & 256) ? kUartRxBit8 : 0));
                correct &= rx.rxFifo.front() == expected;
                rx.rxFifo.clear();
            }
            // Core presents times in integer ns, but the next TX frame must
            // carry the fractional ps phase across that rounded boundary.
            tx.txDueNs = completeNs;
        }
        const uint64_t halfBits = 512ull * (2 * (1u + bits + (parity != 0)) + stops);
        const uint64_t expectedPs = 123000 + (halfBits * 30'375'000 + 6) / 7;
        correct &= usartClockEdgeNs(tx.txClock, 0) == (expectedPs + 999) / 1000;
    }
    check(correct, "rational UART: 55k frames retain phase, silent/edge completion and RX data agree");
    UartWire u;
    u.halfPeriodNum = 30'375'000; u.halfPeriodDen = 7;
    u.txFifo.push_back(0xff);
    usartStartTx(u, 0);
    const uint64_t end = usartCeilNs(u.txSignal.end);
    // A divider/format write while shifting affects the following frame only.
    u.bitPeriodNs = 100; u.halfPeriodNum = 50'000; u.halfPeriodDen = 1;
    u.dataBits = 5; u.stopHalfBits = 4; u.txInv = true;
    while (u.txActive) usartAdvanceTx(u, u.txDueNs);
    check(u.txMonitor.size() == 1 && u.txMonitor.front() == 0xff && usartClockEdgeNs(u.txClock, 0) == end,
          "rational TX retains active frame format and period across a register change");
    UartWire delayed;
    delayed.halfPeriodNum = 30'375'000; delayed.halfPeriodDen = 7;
    delayed.txFifo.push_back(0x55);
    usartStartTx(delayed, 50);
    const uint64_t exactEnd = usartCeilNs(delayed.txSignal.end);
    while (delayed.txActive) usartAdvanceTx(delayed, delayed.txDueNs + 250);
    check(usartClockEdgeNs(delayed.txClock, 0) == exactEnd && delayed.txMonitor.front() == 0x55,
          "late dispatch preserves rational frame completion and data");
}

static void testRationalBreakAndMonitor() {
    bool correct = true;
    for (bool inverted : {false, true}) {
        UartWire tx, rx;
        for (auto* wire : {&tx, &rx}) {
            wire->halfPeriodNum = 30'375'000; wire->halfPeriodDen = 7;
            wire->bitPeriodNs = 8678;
        }
        tx.txInv = rx.rxInv = inverted;
        tx.txLinked = true;
        tx.txBreakBits = 13;
        usartStartBreak(tx, 17);
        const uint64_t end = 17 + (26ull * 30'375'000 + 6999) / 7000;
        correct &= tx.txDueNs == end && tx.txFramesOut.empty() && tx.txLevel == inverted;
        usartSetRxLevel(rx, tx.txLevel, 17);
        usartSampleRxUntil(rx, end);
        correct &= rx.rxFifo.size() == 1 && rx.rxFifo.front() == (kUartRxBreak | kUartRxFrameErr);
        rx.rxFifo.clear();
        usartAdvanceTx(tx, end + 50); // a late dispatcher still ends at the original virtual deadline
        usartSetRxLevel(rx, tx.txLevel, end);
        correct &= !tx.txActive && !tx.txBreaking && tx.txLevel != inverted &&
                   tx.txMonitor.empty() && tx.txWireTap.empty() && usartClockEdgeNs(tx.txClock, 0) == end;
        // A valid stop interval after break allows reception of the next byte.
        const uint64_t next = end + 9000;
        tx.txFifo.push_back(0x55);
        usartStartTx(tx, next);
        usartSetRxLevel(rx, tx.txLevel, next);
        for (unsigned guard = 0; tx.txActive && guard < 32; ++guard) {
            const uint64_t at = std::min(tx.txDueNs, rx.rxDueNs);
            if (tx.txDueNs <= at) { usartAdvanceTx(tx, at); usartSetRxLevel(rx, tx.txLevel, at); }
            if (rx.rxDueNs <= at) usartSampleRxUntil(rx, at);
        }
        correct &= rx.rxFifo.size() == 1 && rx.rxFifo.front() == 0x55 && tx.txMonitor.back() == 0x55;
    }
    check(correct, "rational break: exact duration/inversion, RX error flags, no fake TX byte and next byte recovers");

    UartWire paced;
    paced.halfPeriodNum = 30'375'000; paced.halfPeriodDen = 7;
    uint8_t bytes[4096];
    for (size_t i = 0; i < sizeof(bytes); ++i) bytes[i] = static_cast<uint8_t>(i);
    check(usartQueuePacedRx(paced, bytes, sizeof(bytes)) == sizeof(bytes), "monitor queues all paced bytes");
    usartAdvancePacedRx(paced, 1000);
    const uint64_t first = 1000 + LSDN_GUEST_MAX_LEAD_NS;
    correct = paced.rxFifo.empty() && paced.rxPacedDueNs == first;
    usartAdvancePacedRx(paced, first - 1);
    correct &= paced.rxFifo.empty();
    for (size_t i = 0; i < sizeof(bytes); ++i) {
        const uint64_t due = paced.rxPacedDueNs;
        usartAdvancePacedRx(paced, due + 9); // small late dispatch must not accumulate 9 ns per byte
        correct &= paced.rxFifo.size() == 1 && paced.rxFifo.front() == bytes[i];
        paced.rxFifo.clear();
        const uint64_t expected = first + ((i + 1) * 20ull * 30'375'000 + 6999) / 7000;
        correct &= paced.rxPacedDueNs == expected;
    }
    correct &= paced.rxPaced.empty() && paced.rxMonitor.size() == sizeof(bytes);
    check(correct, "4096 monitor bytes retain rational cadence and order under small dispatch delays");

    const uint8_t queued[]{0x12, 0x34, 0x56};
    UartWire full;
    full.halfPeriodNum = 30'375'000; full.halfPeriodDen = 7;
    usartQueuePacedRx(full, queued, sizeof(queued));
    usartAdvancePacedRx(full, 0);
    full.rxFifo.resize(128, 0xaa);
    const uint64_t due = full.rxPacedDueNs;
    usartAdvancePacedRx(full, due);
    correct = full.rxFifo.size() == 128 && full.rxPaced.size() == 3 && full.rxMonitor.empty() && full.rxPacedDueNs > due;
    full.rxFifo.clear();
    usartAdvancePacedRx(full, full.rxPacedDueNs);
    correct &= full.rxFifo.size() == 1 && full.rxFifo.front() == 0x12 && full.rxPaced.size() == 2;
    full.rxFifo.clear();
    full.rxPhase = UartRxPhase::Data;
    const uint64_t late = full.rxPacedDueNs + 1'000'000;
    usartAdvancePacedRx(full, late);
    correct &= full.rxFifo.empty() && full.rxPaced.size() == 2;
    full.rxPhase = UartRxPhase::Idle;
    usartAdvancePacedRx(full, late);
    correct &= full.rxFifo.size() == 1 && full.rxFifo.front() == 0x34 && full.rxPacedDueNs > late && full.rxPaced.size() == 1;
    full.rxFifo.clear();
    const uint64_t changed = full.rxPacedDueNs;
    full.halfPeriodNum = 50'000; full.halfPeriodDen = 1;
    usartAdvancePacedRx(full, changed);
    correct &= full.rxFifo.size() == 1 && full.rxFifo.front() == 0x56 && full.rxPaced.empty() && full.rxPacedDueNs == changed + 1000;
    check(correct, "monitor backpressure/busy RX keeps bytes; long stalls reanchor without bursts; divider change takes effect");
}

int main() {
    testRationalBreakAndMonitor();
    testRationalUartWire();
    testUartPrediction();
    testCapacitance();
    testAdcStream();
    testVirtualSerial();
    std::printf("%d falha(s)\n", failures);
    return failures ? 1 : 0;
}
