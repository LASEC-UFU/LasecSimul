// Os componentes que qualquer adaptador de MCU usa (core/include/lasecsimul/adapter), sem chip e sem QEMU.
#include "lasecsimul/adapter/AdcStream.hpp"
#include "lasecsimul/adapter/CapacitanceProbe.hpp"
#include "lasecsimul/adapter/VirtualSerial.hpp"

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

int main() {
    testCapacitance();
    testAdcStream();
    testVirtualSerial();
    std::printf("%d falha(s)\n", failures);
    return failures ? 1 : 0;
}
