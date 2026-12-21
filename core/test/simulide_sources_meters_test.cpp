// Teste de integração dos componentes "Fontes"/"Medidores" portados do SimulIDE (ver pasta
// Medidores/Fontes da paleta original) — Battery, Rail, FixedVolt, VoltSource, CurrSource,
// Csource, Clock, Ampmeter, Oscope, LogicAnalyzer. Mesmo padrão de voltage_divider_test.cpp/
// diode_test.cpp: settleStep() chamado direto, sem framework de teste.
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <thread>
#include "components/meters/Ampmeter.hpp"
#include "components/meters/LogicAnalyzer.hpp"
#include "components/meters/Oscope.hpp"
#include "components/control/SignalConstant.hpp"
#include "app/InstrumentHistoryFilter.hpp"
#include "components/connectors/Tunnel.hpp"
#include "components/other/Ground.hpp"
#include "components/passive/Resistor.hpp"
#include "components/sources/Battery.hpp"
#include "components/sources/Clock.hpp"
#include "components/sources/WaveGen.hpp"
#include "components/sources/Csource.hpp"
#include "components/sources/CurrSource.hpp"
#include "components/sources/DcVoltageSource.hpp"
#include "components/sources/FixedVolt.hpp"
#include "components/sources/Rail.hpp"
#include "components/sources/VoltSource.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "session/SimulationSession.hpp"

using namespace lasecsimul;
using namespace lasecsimul::registry;
using namespace lasecsimul::plugins;
using namespace lasecsimul::session;

namespace {

int failures = 0;

void check(bool ok, const char* label) {
    if (ok) std::printf("OK: %s\n", label);
    else {
        std::fprintf(stderr, "FALHOU: %s\n", label);
        failures++;
    }
}

bool nearlyEqual(double a, double b, double eps) { return std::abs(a - b) < eps; }

/** Leitura de corrente (opção 1 do plano): convenção PASSIVA, validada em
 * voltage_divider_test.cpp -- entrando no primeiro pino listado, saindo no segundo (ou na terra
 * implícita, pros componentes de 1 pino). Fonte fornecendo energia aparece NEGATIVA. */
void checkCurrent(const SimulationSession& session, uint32_t component, double expected, double eps,
                   const char* label) {
    const std::optional<double> current = session.componentCurrent(component);
    if (!current) {
        std::fprintf(stderr, "FALHOU: %s -- current() devolveu nullopt\n", label);
        failures++;
        return;
    }
    check(nearlyEqual(*current, expected, eps), label);
}

ComponentParams withProp(const char* name, double value) {
    ComponentParams p;
    p.properties[name] = value;
    return p;
}

void registerCommon(ComponentRegistry& reg) {
    reg.registerFactory("other.ground", [](const ComponentParams&) { return std::make_unique<components::Ground>(Pin{"pin"}); });
    reg.registerFactory("passive.resistor", [](const ComponentParams& p) {
        return std::make_unique<components::Resistor>(std::array<Pin, 2>{Pin{"p1"}, Pin{"p2"}}, p.property("resistance", 1000.0));
    });
}

void testBatteryDividesVoltageWithInternalResistance() {
    GlobalPluginCache cache;
    SimulationSession session(cache);
    registerCommon(session.components());
    session.components().registerFactory("sources.battery", [](const ComponentParams& p) {
        return std::make_unique<components::Battery>(std::array<Pin, 2>{Pin{"p1"}, Pin{"p2"}}, p.property("voltage", 5.0),
                                                      p.property("resistance", 1.0));
    });

    ComponentParams batteryParams;
    batteryParams.properties["voltage"] = 10.0;
    batteryParams.properties["resistance"] = 1.0; // 1 ohm interno
    const uint32_t battery = session.addComponent("sources.battery", batteryParams);
    const uint32_t load = session.addComponent("passive.resistor", withProp("resistance", 9.0)); // 9 ohm externo
    const uint32_t ground = session.addComponent("other.ground", {});

    session.connectWire(battery, "p1", load, "p1");
    session.connectWire(load, "p2", battery, "p2");
    session.connectWire(battery, "p2", ground, "pin");

    for (int i = 0; i < 50 && session.settleStep(); ++i) {}

    const double voltLoad = session.nodeVoltageOfPin(battery, "p1");
    check(nearlyEqual(voltLoad, 9.0, 1e-3), "Battery: divisor 1ohm interno + 9ohm externo da 9V no terminal");
    // Malha inteira: 10V/(1+9)ohm = 1A. Battery fornecendo energia -> current() negativo.
    checkCurrent(session, battery, -1.0, 1e-3, "Battery: current() = -1A (fornecendo energia pro loop)");
}

void testRailForcesFixedVoltageReferencedToGround() {
    GlobalPluginCache cache;
    SimulationSession session(cache);
    registerCommon(session.components());
    session.components().registerFactory("sources.rail", [](const ComponentParams& p) {
        return std::make_unique<components::Rail>(Pin{"out"}, p.property("voltage", 5.0));
    });

    const uint32_t rail = session.addComponent("sources.rail", withProp("voltage", 3.3));
    const uint32_t load = session.addComponent("passive.resistor", withProp("resistance", 1000.0));
    const uint32_t ground = session.addComponent("other.ground", {});

    session.connectWire(rail, "out", load, "p1");
    session.connectWire(load, "p2", ground, "pin");

    for (int i = 0; i < 50 && session.settleStep(); ++i) {}

    check(nearlyEqual(session.nodeVoltageOfPin(rail, "out"), 3.3, 1e-3), "Rail: pino forcado em 3.3V sem segundo terminal explicito");
    // 3.3V/1k = 3.3mA pra carga; Rail fornecendo -> current() negativo.
    checkCurrent(session, rail, -0.0033, 1e-5, "Rail: current() = -3.3mA (fornecendo pra carga)");
}

void testFixedVoltOnOff() {
    GlobalPluginCache cache;
    SimulationSession session(cache);
    registerCommon(session.components());
    session.components().registerFactory("sources.fixed_volt", [](const ComponentParams& p) {
        return std::make_unique<components::FixedVolt>(Pin{"out"}, p.property("voltage", 5.0), p.property("out", true));
    });

    ComponentParams onParams;
    onParams.properties["voltage"] = 5.0;
    onParams.properties["out"] = true;
    const uint32_t fv = session.addComponent("sources.fixed_volt", onParams);
    const uint32_t load = session.addComponent("passive.resistor", withProp("resistance", 1000.0));
    const uint32_t ground = session.addComponent("other.ground", {});
    session.connectWire(fv, "out", load, "p1");
    session.connectWire(load, "p2", ground, "pin");

    for (int i = 0; i < 50 && session.settleStep(); ++i) {}
    check(nearlyEqual(session.nodeVoltageOfPin(fv, "out"), 5.0, 1e-3), "FixedVolt ligado: forca 5V");
    checkCurrent(session, fv, -0.005, 1e-5, "FixedVolt ligado: current() = -5mA (5V/1k pra carga)");

    session.setProperty(fv, "out", PropertyValue{false});
    for (int i = 0; i < 50 && session.settleStep(); ++i) {}
    check(nearlyEqual(session.nodeVoltageOfPin(fv, "out"), 0.0, 1e-3), "FixedVolt desligado: pino flutua, resolvido em 0V pelo solver");
    checkCurrent(session, fv, 0.0, 1e-9, "FixedVolt desligado: current() = 0 (sem contribuicao real)");
}

void testVoltSourceReflectsValueProperty() {
    GlobalPluginCache cache;
    SimulationSession session(cache);
    registerCommon(session.components());
    session.components().registerFactory("sources.voltage_source", [](const ComponentParams& p) {
        return std::make_unique<components::VoltSource>(Pin{"out"}, p.property("value", 5.0), p.property("minValue", 0.0),
                                                         p.property("maxValue", 10.0));
    });

    ComponentParams params;
    params.properties["value"] = 7.0;
    params.properties["minValue"] = 0.0;
    params.properties["maxValue"] = 10.0;
    const uint32_t vs = session.addComponent("sources.voltage_source", params);
    const uint32_t load = session.addComponent("passive.resistor", withProp("resistance", 1000.0));
    const uint32_t ground = session.addComponent("other.ground", {});
    session.connectWire(vs, "out", load, "p1");
    session.connectWire(load, "p2", ground, "pin");

    for (int i = 0; i < 50 && session.settleStep(); ++i) {}
    check(nearlyEqual(session.nodeVoltageOfPin(vs, "out"), 7.0, 1e-3), "VoltSource: value=7V dentro de [0,10] aplicado ao pino");
    checkCurrent(session, vs, -0.007, 1e-5, "VoltSource: current() = -7mA (7V/1k pra carga)");
}

void testCurrSourceDrivesKnownCurrentThroughResistor() {
    GlobalPluginCache cache;
    SimulationSession session(cache);
    registerCommon(session.components());
    session.components().registerFactory("sources.current_source", [](const ComponentParams& p) {
        return std::make_unique<components::CurrSource>(Pin{"out"}, p.property("value", 1.0), p.property("minValue", 0.0),
                                                         p.property("maxValue", 1.0));
    });

    ComponentParams params;
    params.properties["value"] = 0.01; // 10mA
    params.properties["minValue"] = 0.0;
    params.properties["maxValue"] = 0.01;
    const uint32_t cs = session.addComponent("sources.current_source", params);
    const uint32_t load = session.addComponent("passive.resistor", withProp("resistance", 1000.0)); // 1k
    const uint32_t ground = session.addComponent("other.ground", {});
    session.connectWire(cs, "out", load, "p1");
    session.connectWire(load, "p2", ground, "pin");

    for (int i = 0; i < 50 && session.settleStep(); ++i) {}
    // V = I*R = 0.01 * 1000 = 10V
    check(nearlyEqual(session.nodeVoltageOfPin(cs, "out"), 10.0, 1e-2), "CurrSource: 10mA por 1k produz 10V (Ohm)");
    checkCurrent(session, cs, -0.01, 1e-9, "CurrSource: current() = -10mA (constante, independente da carga)");
}

void testCsourceVoltageControlledCurrentSource() {
    GlobalPluginCache cache;
    SimulationSession session(cache);
    registerCommon(session.components());
    session.components().registerFactory("sources.dc_voltage", [](const ComponentParams& p) {
        return std::make_unique<components::DcVoltageSource>(std::array<Pin, 2>{Pin{"p1"}, Pin{"p2"}}, p.property("voltage", 5.0));
    });
    session.components().registerFactory("sources.controlled_source", [](const ComponentParams& p) {
        return std::make_unique<components::Csource>(
            std::array<Pin, 4>{Pin{"cp"}, Pin{"cm"}, Pin{"s1"}, Pin{"s2"}}, p.property("controlPins", true),
            p.property("currSource", true), p.property("currControl", false), p.property("gain", 1.0),
            p.property("voltage", 5.0), p.property("current", 1.0));
    });

    // Fonte de controle: 2V entre cp/cm. Csource em modo VCCS com gain=0.01 (transcondutancia 0.01 A/V)
    // deveria injetar 0.02A em s1/s2 -- por um resistor de 100ohm, V = 0.02*100 = 2V.
    const uint32_t controlSource = session.addComponent("sources.dc_voltage", withProp("voltage", 2.0));
    ComponentParams csourceParams;
    csourceParams.properties["controlPins"] = true;
    csourceParams.properties["currSource"] = true;
    csourceParams.properties["currControl"] = false;
    csourceParams.properties["gain"] = 0.01;
    const uint32_t csource = session.addComponent("sources.controlled_source", csourceParams);
    const uint32_t load = session.addComponent("passive.resistor", withProp("resistance", 100.0));
    const uint32_t ground = session.addComponent("other.ground", {});

    session.connectWire(controlSource, "p1", csource, "cp");
    session.connectWire(controlSource, "p2", csource, "cm");
    session.connectWire(controlSource, "p2", ground, "pin");
    session.connectWire(csource, "s1", load, "p1");
    session.connectWire(csource, "s2", load, "p2");
    session.connectWire(csource, "s2", ground, "pin");

    for (int i = 0; i < 100 && session.settleStep(); ++i) {}

    const double vS1 = session.nodeVoltageOfPin(csource, "s1");
    const double vS2 = session.nodeVoltageOfPin(csource, "s2");
    std::printf("[info] Csource VCCS: Vs1=%.6f Vs2=%.6f (esperado ~2V de diferenca)\n", vS1, vS2);
    check(nearlyEqual(vS1 - vS2, 2.0, 0.05), "Csource (VCCS): 2V de controle * gain 0.01 * 100ohm = 2V na saida");
    checkCurrent(session, csource, -0.02, 1e-3, "Csource: current() = -20mA (gain*Vcontrol fornecida pra carga)");
}

void testAmpmeterMeasuresSeriesCurrentAndForwardsToOutputPin() {
    GlobalPluginCache cache;
    SimulationSession session(cache);
    registerCommon(session.components());
    session.components().registerFactory("sources.dc_voltage", [](const ComponentParams& p) {
        return std::make_unique<components::DcVoltageSource>(std::array<Pin, 2>{Pin{"p1"}, Pin{"p2"}}, p.property("voltage", 5.0));
    });
    session.components().registerFactory("meters.ampmeter", [](const ComponentParams& p) {
        return std::make_unique<components::Ampmeter>(std::array<Pin, 3>{Pin{"lPin"}, Pin{"rPin"}, Pin{"outPin"}},
                                                       p.property("resistance", 1e-6));
    });

    // 10V numa malha com resistor de 1k em serie com o amperimetro (quase ideal): I ~ 10mA.
    const uint32_t source = session.addComponent("sources.dc_voltage", withProp("voltage", 10.0));
    const uint32_t r1 = session.addComponent("passive.resistor", withProp("resistance", 1000.0));
    const uint32_t amp = session.addComponent("meters.ampmeter", {});
    const uint32_t ground = session.addComponent("other.ground", {});

    session.connectWire(source, "p1", r1, "p1");
    session.connectWire(r1, "p2", amp, "lPin");
    session.connectWire(amp, "rPin", source, "p2");
    session.connectWire(source, "p2", ground, "pin");

    for (int i = 0; i < 50 && session.settleStep(); ++i) {}

    const double current = (session.nodeVoltageOfPin(source, "p1") - session.nodeVoltageOfPin(amp, "rPin")) / 1000.0;
    check(nearlyEqual(current, 0.01, 1e-4), "Ampmeter: 10V/1k produz ~10mA na malha");

    // outPin deve refletir a corrente medida como tensao analogica (mesmo papel do Meter::m_outPin do SimulIDE).
    const double outVoltage = session.nodeVoltageOfPin(amp, "outPin");
    check(nearlyEqual(outVoltage, current, 1e-4), "Ampmeter: outPin reflete a corrente medida como tensao analogica");
    checkCurrent(session, amp, 0.01, 1e-4, "Ampmeter: current() = +10mA (lPin->rPin, mesmo valor de outPin)");
    const auto unitError = session.setProperty(amp, "displayUnit", PropertyValue{std::string("mA")});
    check(!unitError.has_value(), "Ampmeter: aceita escala exibida em mA sem alterar a corrente do circuito");
    checkCurrent(session, amp, 0.01, 1e-4, "Ampmeter: escala exibida nao altera a medida fisica em ampères");

    // A corrente muda sem que a tensão nos pinos do amperímetro mude além do limiar de propagação
    // (1 µΩ). Antes ele não era reestampado e a leitura ficava
    // congelada em 10 mA (bug do laço do LD301: osciloscópio mudava, amperímetro não).
    // Com µA a queda em 1 µΩ fica em picovolts, abaixo do limiar de 1 nV.
    check(!session.setProperty(r1, "resistance", 1e6).has_value(), "Ampmeter: resistor da malha muda para 1M");
    for (int i = 0; i < 50 && session.settleStep(); ++i) {}
    checkCurrent(session, amp, 10e-6, 1e-10, "Ampmeter: 10V/1M = 10uA");
    check(!session.setProperty(r1, "resistance", 2e6).has_value(), "Ampmeter: resistor da malha muda para 2M");
    for (int i = 0; i < 50 && session.settleStep(); ++i) {}
    checkCurrent(session, amp, 5e-6, 1e-10, "Ampmeter: leitura acompanha a solução nova (10V/2M = 5uA), sem ficar congelada");
    check(nearlyEqual(session.nodeVoltageOfPin(amp, "outPin"), 5e-6, 1e-10), "Ampmeter: outPin acompanha a leitura nova");
}

void testClockTogglesOverTime() {
    GlobalPluginCache cache;
    SimulationSession session(cache);
    registerCommon(session.components());
    session.components().registerFactory("sources.clock", [&session](const ComponentParams& p) {
        return std::make_unique<components::Clock>(session.scheduler(), Pin{"out"}, p.property("voltage", 5.0),
                                                    p.property("freqHz", 1000.0), p.property("alwaysOn", true));
    });

    ComponentParams params;
    params.properties["voltage"] = 5.0;
    params.properties["freqHz"] = 1000.0; // periodo 1ms, half-period 500us = 500.000ns
    params.properties["alwaysOn"] = true;
    const uint32_t clock = session.addComponent("sources.clock", params);
    const uint32_t load = session.addComponent("passive.resistor", withProp("resistance", 1000.0));
    const uint32_t ground = session.addComponent("other.ground", {});
    session.connectWire(clock, "out", load, "p1");
    session.connectWire(load, "p2", ground, "pin");

    for (int i = 0; i < 50 && session.settleStep(); ++i) {}
    const double v0 = session.nodeVoltageOfPin(clock, "out");

    session.scheduler().runUntil(600000); // avanca 600us, passou o primeiro half-period (500us)
    for (int i = 0; i < 50 && session.settleStep(); ++i) {}
    const double v1 = session.nodeVoltageOfPin(clock, "out");

    std::printf("[info] Clock: v0=%.3f v1=%.3f apos avancar 600us (half-period=500us)\n", v0, v1);
    check(!nearlyEqual(v0, v1, 0.5), "Clock: alterna de estado apos meio periodo (auto-agendado via Scheduler)");
    // Depois do toggle, v1 deveria estar no nivel alto (5V) -- 5V/1k = -5mA fornecida pra carga.
    checkCurrent(session, clock, -0.005, 1e-4, "Clock: current() = -5mA no nivel alto (5V/1k pra carga)");
}

void testWaveGenSquareWaveOutputsExpectedVoltageAndCurrent() {
    GlobalPluginCache cache;
    SimulationSession session(cache);
    registerCommon(session.components());
    session.components().registerFactory("sources.wave_gen", [&session](const ComponentParams& p) {
        return std::make_unique<components::WaveGen>(session.scheduler(), std::array<Pin, 2>{Pin{"out"}, Pin{"gnd"}},
                                                      p.property("freqHz", 1000.0));
    });

    // waveType=Square, semiAmplitude/midVoltage/duty/bipolar/floating nos defaults (2.5V, 0V, 50%,
    // false, false) -- vOut=1 na primeira amostra (fase 0 < duty), então alvo = voltBase +
    // semiAmplitude*2*1 = -2.5 + 5 = 2.5V. waveType não dá pra passar no construtor (só freqHz) --
    // mesmo caminho que a Extension usa via "setProperty" depois do addComponent.
    const uint32_t wave = session.addComponent("sources.wave_gen", withProp("freqHz", 1000.0));
    const auto waveTypeError = session.setProperty(wave, "waveType", PropertyValue{std::string("Square")});
    check(!waveTypeError.has_value(), "WaveGen: setProperty aceita waveType=Square");
    if (waveTypeError) std::printf("[info] WaveGen setProperty erro: %s\n", waveTypeError->c_str());
    const uint32_t load = session.addComponent("passive.resistor", withProp("resistance", 1000.0));
    const uint32_t ground = session.addComponent("other.ground", {});
    session.connectWire(wave, "out", load, "p1");
    session.connectWire(load, "p2", ground, "pin");

    for (int i = 0; i < 50 && session.settleStep(); ++i) {}

    const double voltOut = session.nodeVoltageOfPin(wave, "out");
    std::printf("[info] WaveGen square (1a amostra): V_out=%.6f\n", voltOut);
    check(nearlyEqual(voltOut, 2.5, 1e-2), "WaveGen: onda quadrada na 1a amostra fica no nivel alto (2.5V)");
    // 2.5V/1k = 2.5mA fornecida pra carga -> current() negativo.
    checkCurrent(session, wave, -0.0025, 1e-4, "WaveGen: current() = -2.5mA no nivel alto");
}

/** Achado 2026-12-09: as amostras do WaveGen (100 por ciclo) e as bordas do Clock eram eventos rígidos
 * do lockstep do ESP32, e cada uma parava o QEMU para uma ida e volta com o Core. Cinco geradores de
 * 2..100 Hz deixavam a simulação a 0,2x do tempo real. Elas são suaves: entram no próximo evento (o
 * horizonte de entrada, que faz uma leitura de GPIO_IN/ADC sincronizar) e ficam fora do próximo
 * evento rígido. */
void testSourceSamplesAreSoftLockstepEvents() {
    simulation::Scheduler* schedulerPtr = nullptr;
    simulation::Scheduler scheduler(2, [&schedulerPtr] {
        schedulerPtr->dirtySet().clear();
        return false;
    });
    schedulerPtr = &scheduler;
    scheduler.setMaximumTimeStepNs(0);
    scheduler.setRealTimeRate(0.0);
    // Teto antes da primeira amostra: o Scheduler para nele e relata os dois horizontes.
    scheduler.setExactAdvanceLimitCallback([] { return std::optional<uint64_t>(5'000); });
    std::atomic<uint64_t> nextNs{0}, nextHardNs{0};
    std::atomic<int> settled{0};
    scheduler.setTimeSettledCallback([&](uint64_t, uint64_t next, uint64_t nextHard) {
        nextNs.store(next);
        nextHardNs.store(nextHard);
        settled.fetch_add(1);
    });
    components::WaveGen wave(scheduler, std::array<Pin, 2>{Pin{"out"}, Pin{"gnd"}}, 1000.0); // 10 us/amostra
    components::Clock clock(scheduler, Pin{"clk"}, 5.0, 1000.0, true);                         // 500 us/borda
    wave.onAssignedIndex(0);
    clock.onAssignedIndex(1);
    scheduler.start();
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    scheduler.stop();
    std::printf("[info] fontes: settled=%d next=%llu nextHard=%llu\n", settled.load(),
                static_cast<unsigned long long>(nextNs.load()), static_cast<unsigned long long>(nextHardNs.load()));
    check(settled.load() > 0, "WaveGen/Clock: Scheduler relata os horizontes no teto do lockstep");
    check(nextNs.load() == 10'000, "WaveGen/Clock: a proxima amostra continua no horizonte de entrada");
    check(nextHardNs.load() == std::numeric_limits<uint64_t>::max(),
          "WaveGen/Clock: amostras e bordas de fonte nao limitam o horizonte rigido do lockstep");
}

uint64_t readU64(const std::vector<uint8_t>& bytes, size_t offset) {
    uint64_t value = 0;
    std::memcpy(&value, bytes.data() + offset, sizeof(value));
    return value;
}
uint32_t readU32(const std::vector<uint8_t>& bytes, size_t offset) {
    uint32_t value = 0;
    std::memcpy(&value, bytes.data() + offset, sizeof(value));
    return value;
}

uint16_t readU16(const std::vector<uint8_t>& bytes, size_t offset) {
    uint16_t value = 0;
    if (offset + sizeof(value) <= bytes.size()) std::memcpy(&value, bytes.data() + offset, sizeof(value));
    return value;
}
double readF64(const std::vector<uint8_t>& bytes, size_t offset) {
    double value = 0;
    std::memcpy(&value, bytes.data() + offset, sizeof(value));
    return value;
}

/** Prova que `Oscope::getState()` grava histórico com timestamp REAL de tempo simulado (não um
 * contador de poll de IPC) -- 2026-06-29, resolve a limitação anotada na sessão anterior. Avança o
 * Scheduler "a seco" (`runUntil` + `markDirty` manual -- Oscope não se auto-agenda, só amostra a
 * cada `stamp()`) por mais do que `kHistoryCapacity` voltas pra provar também o wraparound do ring
 * buffer (mais antigas saem, contagem nunca passa da capacidade). */
void testOscopeRecordsTimestampedHistoryWithWraparound() {
    GlobalPluginCache cache;
    SimulationSession session(cache);
    registerCommon(session.components());
    session.components().registerFactory("meters.oscope", [&session](const ComponentParams& p) {
        const auto pos = p.pins<5>();
        return std::make_unique<components::Oscope>(
            session.scheduler(), std::array<Pin, 5>{Pin{pos[0].id.empty() ? "ch0" : pos[0].id},
                                                     Pin{pos[1].id.empty() ? "ch1" : pos[1].id},
                                                     Pin{pos[2].id.empty() ? "ch2" : pos[2].id},
                                                     Pin{pos[3].id.empty() ? "ch3" : pos[3].id},
                                                     Pin{pos[4].id.empty() ? "ref" : pos[4].id}});
    });
    session.components().registerFactory("sources.dc_voltage", [](const ComponentParams& p) {
        return std::make_unique<components::DcVoltageSource>(std::array<Pin, 2>{Pin{"p1"}, Pin{"p2"}}, p.property("voltage", 5.0));
    });

    ComponentParams oscopeParams;
    oscopeParams.properties["filter"] = 0.27;
    oscopeParams.properties["autoScale"] = false;
    oscopeParams.properties["tracks"] = 3.0;
    oscopeParams.properties["sampleIntervalNs"] = 50'000.0;
    const uint32_t oscope = session.addComponent("meters.oscope", oscopeParams);
    check(std::get<double>(*session.propertyValueOf(oscope, "filter")) == 0.27 &&
          !std::get<bool>(*session.propertyValueOf(oscope, "autoScale")) &&
          std::get<double>(*session.propertyValueOf(oscope, "tracks")) == 3.0 &&
          std::get<double>(*session.propertyValueOf(oscope, "sampleIntervalNs")) == 50'000.0,
          "Oscope: todas as propriedades declaradas são hidratadas genericamente ao reabrir");
    const uint32_t source = session.addComponent("sources.dc_voltage", withProp("voltage", 3.3));
    const uint32_t ground = session.addComponent("other.ground", {});
    session.connectWire(source, "p1", oscope, "ch0");
    session.connectWire(source, "p2", ground, "pin");

    for (int i = 0; i < 10 && session.settleStep(); ++i) {}
    check(nearlyEqual(readF64(session.getComponentState(oscope), 0), 3.3, 1e-6),
          "Oscope: referência desconectada mantém compatibilidade e mede em relação ao GND");

    const uint32_t reference = session.addComponent("sources.dc_voltage", withProp("voltage", 1.3));
    session.connectWire(reference, "p1", oscope, "ref");
    session.connectWire(reference, "p2", ground, "pin");
    for (int i = 0; i < 10 && session.settleStep(); ++i) {}

    // Intervalo padrao de amostra e' 50000ns -- avanca de 60000ns em 60000ns (sempre > intervalo,
    // sempre grava 1 amostra nova por rodada) por mais voltas que a capacidade do buffer (512).
    constexpr uint64_t kStepNs = 60'000;
    constexpr int kRounds = static_cast<int>(components::Oscope::kHistoryCapacity) + 50;
    for (int round = 0; round < kRounds; ++round) {
        session.scheduler().runUntil(session.scheduler().nowNs() + kStepNs);
        session.scheduler().markDirty(oscope);
        for (int i = 0; i < 5 && session.settleStep(); ++i) {}
    }

    const std::vector<uint8_t> state = session.getComponentState(oscope);
    check(state.size() >= sizeof(double) * 4 + sizeof(uint32_t), "Oscope: getState() devolve pelo menos o cabecalho (4 doubles + contagem)");
    const std::vector<uint8_t> telemetry = session.getComponentTelemetryState(oscope);
    check(telemetry.size() == sizeof(double) * 4,
          "Oscope: telemetria periodica devolve so as leituras atuais, nunca o historico inteiro");
    check(nearlyEqual(readF64(state, 0), 2.0, 1e-6), "Oscope: canal mede diferencialmente 3.3V - referência 1.3V = 2.0V");

    const uint32_t sampleCount = readU32(state, sizeof(double) * 4);
    check(sampleCount == components::Oscope::kHistoryCapacity,
          "Oscope: contagem de amostras satura na capacidade do ring buffer (nunca excede, mesmo apos muitas voltas)");

    std::vector<std::optional<ComponentTelemetryHistoryStats>> historyStats;
    session.getComponentTelemetryStates({oscope}, {4}, &historyStats);
    check(historyStats.size() == 1 && historyStats.front().has_value(),
          "Oscope: telemetria da janela expõe contadores no mesmo snapshot do histórico");
    if (!historyStats.empty() && historyStats.front()) {
        const auto& stats = *historyStats.front();
        check(stats.totalRecorded == stats.bufferedSamples + stats.overwritten + stats.cleared,
              "Oscope: amostras geradas são contabilizadas no buffer, sobrescritas ou limpas pelo reset");
        check(stats.bufferedSamples == sampleCount && stats.sampleIntervalNs == 50'000,
              "Oscope: telemetria informa tamanho do buffer e intervalo real");
        check(stats.clockRewinds == 0,
              "Oscope: a execucao com tempo monotono nao registra reset do relogio virtual");
        check(stats.explicitResets == 0,
              "Oscope: a execucao sem restauracao nao registra reset explicito do historico");
    }

    const size_t historyOffset = sizeof(double) * 4 + sizeof(uint32_t);
    const uint64_t firstTimestamp = readU64(state, historyOffset);
    const uint64_t secondTimestamp = readU64(state, historyOffset + 8 + 8);
    const uint64_t lastTimestamp = readU64(state, historyOffset + (sampleCount - 1) * 16);
    check(secondTimestamp > firstTimestamp, "Oscope: timestamps do historico avancam em ordem cronologica (tempo SIMULADO real)");
    check(lastTimestamp > firstTimestamp, "Oscope: timestamp mais recente > timestamp mais antigo ainda no buffer");
    check(nearlyEqual(readF64(state, historyOffset + 8), 2.0, 1e-6), "Oscope: histórico preserva a leitura diferencial de 2.0V");
    std::printf("[info] Oscope: %u amostras, timestamps [%llu .. %llu] ns (passo nominal %lluns)\n",
                sampleCount, static_cast<unsigned long long>(firstTimestamp), static_cast<unsigned long long>(lastTimestamp),
                static_cast<unsigned long long>(kStepNs));
}

void testInstrumentChannelUsesNamedTunnelWithPhysicalWirePrecedence() {
    GlobalPluginCache cache;
    SimulationSession session(cache);
    registerCommon(session.components());
    session.components().registerFactory("connectors.tunnel", [](const ComponentParams&) {
        return std::make_unique<components::Tunnel>(Pin{"pin"});
    });
    session.components().registerFactory("sources.rail", [](const ComponentParams& p) {
        return std::make_unique<components::Rail>(Pin{"out"}, p.property("voltage", 5.0));
    });
    session.components().registerFactory("meters.oscope", [&session](const ComponentParams&) {
        return std::make_unique<components::Oscope>(
            session.scheduler(), std::array<Pin, 5>{Pin{"ch0"}, Pin{"ch1"}, Pin{"ch2"}, Pin{"ch3"}, Pin{"ref"}});
    });

    const uint32_t namedSource = session.addComponent("sources.rail", withProp("voltage", 3.3));
    const uint32_t tunnel = session.addComponent("connectors.tunnel", {});
    session.setTunnelName(tunnel, "pin", "", "SIGNAL");
    session.connectWire(namedSource, "out", tunnel, "pin");

    ComponentParams scopeParams;
    scopeParams.properties["tunnels"] = std::string{"SIGNAL,,,"};
    const uint32_t scope = session.addComponent("meters.oscope", scopeParams);
    for (int i = 0; i < 10 && session.settleStep(); ++i) {}
    check(nearlyEqual(readF64(session.getComponentState(scope), 0), 3.3, 1e-6),
          "Oscope: nome digitado no CH1 observa o Tunnel SIGNAL sem fio visual");
    check(std::get<std::string>(*session.propertyValueOf(scope, "tunnels")) == "SIGNAL,,,",
          "Oscope: lista de túneis é propriedade persistente normalizada por canal");

    const uint32_t physicalSource = session.addComponent("sources.rail", withProp("voltage", 1.2));
    session.connectWire(physicalSource, "out", scope, "ch0");
    for (int i = 0; i < 10 && session.settleStep(); ++i) {}
    check(nearlyEqual(readF64(session.getComponentState(scope), 0), 1.2, 1e-6),
          "Oscope: fio físico no CH1 tem prioridade sobre o nome de túnel");

    session.disconnectWire(physicalSource, "out", scope, "ch0");
    for (int i = 0; i < 10 && session.settleStep(); ++i) {}
    check(nearlyEqual(readF64(session.getComponentState(scope), 0), 3.3, 1e-6),
          "Oscope: remover fio físico reativa automaticamente o túnel digitado");
}

/** Prova o contrato vetorial V2 mantendo o primeiro uint32 como compatibilidade legada. */
void testLogicAnalyzerRecordsTimestampedHistory() {
    GlobalPluginCache cache;
    SimulationSession session(cache);
    registerCommon(session.components());
    session.components().registerFactory("meters.logic_analyzer", [&session](const ComponentParams& p) {
        const auto pos = p.pins<8>();
        std::array<Pin, 8> pins{};
        for (size_t i = 0; i < 8; ++i) pins[i] = Pin{pos[i].id.empty() ? ("ch" + std::to_string(i)) : pos[i].id};
        return std::make_unique<components::LogicAnalyzer>(session.scheduler(), pins, p.property("thresholdRising", 2.5), p.property("thresholdFalling", 2.5));
    });
    session.components().registerFactory("sources.dc_voltage", [](const ComponentParams& p) {
        return std::make_unique<components::DcVoltageSource>(std::array<Pin, 2>{Pin{"p1"}, Pin{"p2"}}, p.property("voltage", 5.0));
    });

    const uint32_t analyzer = session.addComponent("meters.logic_analyzer", {});
    const uint32_t source = session.addComponent("sources.dc_voltage", withProp("voltage", 5.0));
    const uint32_t ground = session.addComponent("other.ground", {});
    session.connectWire(source, "p1", analyzer, "ch0");
    session.connectWire(source, "p2", ground, "pin");

    for (int i = 0; i < 10 && session.settleStep(); ++i) {}
    for (int round = 0; round < 5; ++round) {
        session.scheduler().runUntil(session.scheduler().nowNs() + 60'000);
        session.scheduler().markDirty(analyzer);
        for (int i = 0; i < 5 && session.settleStep(); ++i) {}
    }

    const std::vector<uint8_t> state = session.getComponentState(analyzer);
    check(state.size() >= 12, "LogicAnalyzer: getState() devolve o cabecalho vetorial V2");
    const std::vector<uint8_t> telemetry = session.getComponentTelemetryState(analyzer);
    check(telemetry.size() == sizeof(uint32_t),
          "LogicAnalyzer: telemetria periodica devolve so o mask atual");
    const uint32_t latestMask = readU32(state, 0);
    check((latestMask & 1u) == 1u, "LogicAnalyzer: bitmask mais recente marca ch0 em alto (5V > limiar de 2.5V)");
    check(readU32(state, 4) == components::LogicAnalyzer::kVectorMagic,
          "LogicAnalyzer: payload declara magic LAV2");
    check(readU16(state, 8) == 2 && readU16(state, 10) == 8,
          "LogicAnalyzer: payload declara versao 2 e oito canais escalares legados");

    size_t descriptorOffset = 12;
    size_t packedBytesPerSample = sizeof(uint64_t);
    for (uint16_t channel = 0; channel < readU16(state, 10); ++channel) {
        const uint16_t idLength = readU16(state, descriptorOffset);
        const uint16_t labelLength = readU16(state, descriptorOffset + 2);
        const uint16_t sourceLength = readU16(state, descriptorOffset + 4);
        const uint16_t width = readU16(state, descriptorOffset + 6);
        packedBytesPerSample += std::max<size_t>(1, (width + 7) / 8);
        descriptorOffset += 14 + idLength + labelLength + sourceLength;
    }
    const uint32_t sampleCount = readU32(state, descriptorOffset);
    check(sampleCount >= 5, "LogicAnalyzer: gravou pelo menos uma amostra por rodada de avanco de tempo");
    const size_t historyOffset = descriptorOffset + sizeof(uint32_t);
    const uint64_t firstTimestamp = readU64(state, historyOffset);
    const uint64_t lastTimestamp = readU64(state, historyOffset + (sampleCount - 1) * packedBytesPerSample);
    check(lastTimestamp > firstTimestamp, "LogicAnalyzer: timestamps do historico avancam em tempo simulado real");
    check((state[historyOffset + sizeof(uint64_t)] & 1u) == 1u,
          "LogicAnalyzer: primeiro canal empacotado no historico reflete nivel alto");

    const auto beforeStopStats=session.getInstrumentHistorySnapshot(analyzer).stats;
    session.stopSimulation();
    const auto closedStats=session.getInstrumentHistorySnapshot(analyzer).stats;
    check(closedStats.generation==beforeStopStats.generation && closedStats.toSeq==beforeStopStats.toSeq &&
          closedStats.sealedToSeq==closedStats.toSeq,
          "LogicAnalyzer: parada fecha a cauda sem gerar amostra nem trocar época");
    session.scheduler().resume();
    session.scheduler().runUntil(60'000);
    session.scheduler().markDirty(analyzer);
    for (int i = 0; i < 5 && session.settleStep(); ++i) {}
    const auto restarted = session.getComponentState(analyzer);
    const uint32_t restartedCount = readU32(restarted, descriptorOffset);
    check(restartedCount > 0, "LogicAnalyzer: captura recomeça sem esperar alcançar o tempo da execução anterior");
    if (restartedCount > 0) {
        const uint64_t restartedLast = readU64(restarted, historyOffset + (restartedCount - 1) * packedBytesPerSample);
        check(restartedLast <= session.scheduler().nowNs(),
              "LogicAnalyzer: reinício não entrega timestamps da época anterior como dados atuais");
    }
    std::vector<std::optional<ComponentTelemetryHistoryStats>> stats;
    session.getComponentTelemetryStates({analyzer}, {8}, &stats);
    check(stats.size()==1 && stats[0].has_value(), "LogicAnalyzer: snapshot expõe contadores junto ao histórico");
    if (!stats.empty() && stats[0]) {
        check(stats[0]->clockRewinds==beforeStopStats.clockRewinds && stats[0]->cleared>=sampleCount &&
              stats[0]->generation==beforeStopStats.generation+1,
              "LogicAnalyzer: reinício explícito troca época e contabiliza limpeza sem falso rewind");
        check(stats[0]->bufferedSamples==restartedCount && stats[0]->latestNs<=session.scheduler().nowNs(),
              "LogicAnalyzer: contadores e timestamps pertencem à mesma captura");
    }
    session.scheduler().pause();
    session.scheduler().start();
    bool published=false;
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
    while(!published && std::chrono::steady_clock::now()<deadline) {
        try {
            auto frames=session.getComponentTelemetryStates({analyzer},{8},&stats);
            published=frames.size()==1 && stats.size()==1 && stats[0].has_value();
            if(published) {
                check(stats[0]->bufferedSamples==readU32(frames[0],descriptorOffset) &&
                      stats[0]->clockRewinds==beforeStopStats.clockRewinds &&
                      stats[0]->generation==beforeStopStats.generation+1,
                      "LogicAnalyzer: worker publica histórico e contadores na mesma época, mesmo pausado");
            }
        } catch(const std::exception&) {}
        if(!published) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    session.scheduler().stop();
    check(published,"LogicAnalyzer: snapshot assíncrono entrega a aquisição sem avançar o tempo");
}

void testLosslessSeriesHoldGlobalTimeUntilAcknowledged() {
    for(double rate:{1.0,1.5,2.0,2.5,3.0,0.0}) {
        GlobalPluginCache cache;SimulationSession session(cache);
        session.components().registerFactory("test.flow.constant",[](const ComponentParams& p) {
            return std::make_unique<components::SignalConstant>(p);
        });
        const auto source=session.addComponent("test.flow.constant",withProp("value",7.0));
        const simulation::SeriesSubscriptionRequest request{{{source,"out",0}},1000,8,true};
        const auto id=session.subscribeSeries(request),slow=session.subscribeSeries(request);
        auto& scheduler=session.scheduler();scheduler.configureAdaptiveTimeStep(1000,1,false);
        scheduler.setMaximumTimeStepNs(1000);scheduler.setRealTimeRate(rate);scheduler.start();
        const auto waitForHold=[&] {
            const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
            while(!scheduler.flowControlWaiting() && std::chrono::steady_clock::now()<deadline)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            return scheduler.flowControlWaiting();
        };
        check(waitForHold(),"Series: consumidor lento segura o tempo global em todo fator e Livre");
        const auto held=scheduler.nowNs();
        auto chunk=session.drainSeries(id,std::nullopt,0,0,2);
        check(chunk && chunk->timestampsNs.size()==2 && chunk->lost==0,"Series: primeiras linhas entregues sem lacuna");
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        check(scheduler.nowNs()==held,"Series: ler sem confirmar não libera o buffer nem o relógio");
        scheduler.setRealTimeRate(rate==0?3:0);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        check(scheduler.nowNs()==held,"Series: trocar fator durante retenção preserva o tempo");
        scheduler.setRealTimeRate(rate);
        if(!chunk) {session.stopSimulation();continue;}
        std::vector<uint64_t> times=chunk->timestampsNs;
        auto generation=chunk->generation,cursor=chunk->toSeq,eventCursor=chunk->nextEventSeq;
        scheduler.pause();
        check(session.acknowledgeSeries(id,generation,cursor,eventCursor),"Series: confirmação por geração aceita");
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        check(scheduler.isPaused() && scheduler.nowNs()==held,"Series: confirmação não cancela pausa do usuário");
        scheduler.resume();std::this_thread::sleep_for(std::chrono::milliseconds(10));
        check(scheduler.nowNs()==held,"Series: outro assinante lento continua segurando o circuito");
        check(session.unsubscribeSeries(slow),"Series: fechar consumidor remove somente sua retenção");
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
        while(cursor<13 && std::chrono::steady_clock::now()<deadline) {
            auto next=session.drainSeries(id,generation,cursor,eventCursor,static_cast<uint32_t>(std::min<uint64_t>(2,13-cursor)));
            if(!next) break;
            check(next->lost==0 && next->fromSeq==cursor,"Series: fluxo mantém todas as sequências em ordem");
            for(const auto value:next->columns[0]) check(value==7,"Series: valor gravado não muda com o ritmo do consumidor");
            times.insert(times.end(),next->timestampsNs.begin(),next->timestampsNs.end());
            cursor=next->toSeq;eventCursor=next->nextEventSeq;
            check(session.acknowledgeSeries(id,generation,cursor,eventCursor),"Series: confirmação libera o próximo lote");
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        check(times.size()==13,"Series: treze pontos chegam com buffer de oito linhas");
        for(size_t i=0;i<times.size();++i) check(times[i]==i*1000,"Series: timestamps virtuais preservados sem saltos");
        session.stopSimulation();scheduler.start();check(waitForHold(),"Series: execução nova reinicia o controle de fluxo");
        auto restarted=session.drainSeries(id,generation,cursor,eventCursor,2);
        check(restarted && restarted->generation!=generation && restarted->fromSeq==0,
              "Series: nova execução não fica retida por confirmações da anterior");
        check(restarted && restarted->timestampsNs==std::vector<uint64_t>{0,1000},
              "Series: reinício grava t=0 sem herdar a grade da execução anterior");
        check(!session.acknowledgeSeries(id,generation,cursor,eventCursor),"Series: confirmação obsoleta não libera geração nova");
        session.unsubscribeSeries(id);session.stopSimulation();
        std::printf("LOSSLESS_SERIES rate=%.2f samples=%zu pause=1 multi=1 restart=1\n",rate,times.size());
    }
}

void testOscopeAcquisitionKeepsWireLeadAndDetectsActualRewind() {
    GlobalPluginCache cache;SimulationSession session(cache);registerCommon(session.components());
    components::Oscope* instrument=nullptr;
    session.components().registerFactory("test.history.scope",[&](const ComponentParams&) {
        auto result=std::make_unique<components::Oscope>(session.scheduler(),
            std::array<Pin,5>{Pin{"ch0"},Pin{"ch1"},Pin{"ch2"},Pin{"ch3"},Pin{"ref"}});
        instrument=result.get();return result;
    });
    session.components().registerFactory("test.history.rail",[](const ComponentParams&) {
        return std::make_unique<components::Rail>(Pin{"out"},3.3);
    });
    const auto scope=session.addComponent("test.history.scope",{}),rail=session.addComponent("test.history.rail",{});
    session.connectWire(rail,"out",scope,"ch0");session.scheduler().runUntil(100'000);
    check(instrument->historyStats().oldestNs==0 && instrument->historyStats().bufferedSamples==3,
          "Oscope: aquisição começa em t=0 e segue 50 us antes do tick visual de 60 Hz");
    const IComponentModel::WireTap tap{0,0};const IComponentModel::WireLevels edge{250'000,false,false,false};
    instrument->onWireLevels({std::span(&edge,1),std::span(&tap,1),{},5,{}});
    const auto before=instrument->historyStats();session.scheduler().runUntil(125'000);
    check(before.latestNs>session.scheduler().nowNs() && instrument->historyStats().generation==before.generation &&
          instrument->historyStats().clockRewinds==before.clockRewinds,
          "Oscope: lote de fio adiantado não causa falso retorno do relógio");
    session.scheduler().reset();instrument->sampleAcceptedAt(0);
    check(instrument->historyStats().generation>before.generation && instrument->historyStats().latestNs==0,
          "Oscope: retorno real do Core começa época nova em t=0");
    const auto closedGeneration=instrument->historyStats().generation;
    std::vector<uint8_t> closed(instrument->historyStateSize());instrument->getState(closed.data(),closed.size());
    instrument->closeHistory();instrument->onWireLevels({std::span(&edge,1),std::span(&tap,1),{},5,{}});
    instrument->sampleAcceptedAt(500'000);
    std::vector<uint8_t> afterClosed(closed.size());
    check(instrument->getState(afterClosed.data(),afterClosed.size())==closed.size() && afterClosed==closed,
          "Oscope: closed capture ignores late wire and sampling callbacks");
    instrument->beginHistory();instrument->sampleAcceptedAt(0);
    check(instrument->historyStats().generation==closedGeneration+1 && instrument->historyStats().bufferedSamples==1 &&
          instrument->historyStats().latestNs==0,"Oscope: restart opens a new epoch even when both runs end at zero");
    std::puts("INSTRUMENT_OSCOPE initial=0 interval=50000 visualTickBypassed=1 wireLead=1 rewind=1");
}

void testLogicAnalyzerSealsRowsBeforeAcknowledgement() {
    simulation::Scheduler scheduler(1,[]{return false;});
    std::array<Pin,8> pins{};for(size_t i=0;i<pins.size();++i) pins[i]=Pin{"d"+std::to_string(i)};
    components::LogicAnalyzer analyzer(scheduler,pins,2.5,1.5);
    bindPropertyByName(analyzer.properties(),"sampleIntervalNs",1000.0);
    bindPropertyByName(analyzer.properties(),"signalChannels",std::string{"[{\"id\":\"wide\",\"source\":\"BUS\",\"kind\":\"unsigned\"}]"});
    ResolvedSignal value;value.descriptor={"wide","BUS","wide",SignalValueKind::Unsigned,64,63,0};
    value.elements.assign(64,0);value.elements[63]=value.elements[0]=5;
    analyzer.onResolvedSignalSample(0,std::span(&value,1));
    const auto state=[&] {std::vector<uint8_t> bytes(4096);bytes.resize(analyzer.getState(bytes.data(),bytes.size()));return bytes;};
    const auto before=state();const auto initial=analyzer.historyStats();
    scheduler.runUntil(500);
    const IComponentModel::WireTap tap{0,0};const IComponentModel::WireLevels falling{500,false,false,false};
    analyzer.onWireLevels({std::span(&falling,1),std::span(&tap,1),{},5,{}});
    check(before!=state() && analyzer.historyStats().toSeq==initial.toSeq && initial.sealedToSeq==initial.fromSeq,
          "LogicAnalyzer: borda altera a última linha sem torná-la confirmável");
    scheduler.runUntil(1000);analyzer.onResolvedSignalSample(1000,std::span(&value,1));
    auto stats=analyzer.historyStats();auto sealed=app::sliceInstrumentHistory(state(),true,1,0,1,stats.bufferedSamples);
    uint64_t exact=0;std::memcpy(&exact,sealed.data()+sealed.size()-8,8);
    check(stats.sealedToSeq==1 && exact==(uint64_t{1}<<63),"LogicAnalyzer: prefixo fechado conserva o bit 63 sem conversão para double");
    scheduler.runUntil(1500);const IComponentModel::WireLevels rising{1500,true,false,false};
    analyzer.onWireLevels({std::span(&rising,1),std::span(&tap,1),{},5,{}});
    auto again=app::sliceInstrumentHistory(state(),true,1,0,1,stats.bufferedSamples);
    check(std::memcmp(sealed.data()+sealed.size()-16,again.data()+again.size()-16,16)==0,
          "LogicAnalyzer: alterar a cauda seguinte não altera a amostra já fechada");
    scheduler.runUntil(2000);value.descriptor.width=32;value.descriptor.msb=31;value.elements.resize(32);
    analyzer.onResolvedSignalSample(2000,std::span(&value,1));
    check(analyzer.historyStats().generation>stats.generation && analyzer.historyStats().bufferedSamples==1 &&
          analyzer.historyStats().sealedToSeq==analyzer.historyStats().fromSeq,
          "LogicAnalyzer: mudança de descritor abre época e não reinterpreta prefixo fechado");
    stats=analyzer.historyStats();
    const uint32_t restored=0;analyzer.setState(reinterpret_cast<const uint8_t*>(&restored),4);
    analyzer.setState(reinterpret_cast<const uint8_t*>(&restored),4);
    check(analyzer.historyStats().generation==stats.generation+2 && analyzer.historyStats().toSeq==stats.toSeq,
          "LogicAnalyzer: reset vazio também troca geração sem reutilizar sequência");
    std::puts("INSTRUMENT_SEALED mutableTail=1 sealedStable=1 packed64=1 emptyReset=1 schemaReset=1");
}

void testLogicAnalyzerAccountsForWrapRestoreAndOldWireBatches() {
    simulation::Scheduler scheduler(1, [] { return false; });
    std::array<Pin,8> pins{};
    for(size_t i=0;i<pins.size();++i) pins[i]=Pin{"d"+std::to_string(i)};
    components::LogicAnalyzer analyzer(scheduler,pins,2.5,1.5);
    check(bindPropertyByName(analyzer.properties(),"signalChannels",
          std::string{"[{\"id\":\"x\",\"source\":\"@self.d0\"}]"}).applied,
          "LogicAnalyzer: configuração de um canal aceita");
    ResolvedSignal value;
    value.descriptor={"x","@self.d0","x",SignalValueKind::Digital,1,0,0};
    value.elements={5};
    for(uint64_t i=1;i<=components::LogicAnalyzer::kHistoryCapacity+5;++i) {
        scheduler.runUntil(i*50'000);
        analyzer.onResolvedSignalSample(scheduler.nowNs(),std::span(&value,1));
    }
    auto stats=analyzer.historyStats();
      check(stats.fromSeq==5 && stats.toSeq==components::LogicAnalyzer::kHistoryCapacity+5 &&
            stats.sealedToSeq+1==stats.toSeq && stats.vectorHistory,
            "LogicAnalyzer: cursor exclui a cauda mutável e conserva sequência global no wrap");
      const auto priorGeneration=stats.generation;
    check(stats.overwritten==5 && stats.bufferedSamples==components::LogicAnalyzer::kHistoryCapacity,
          "LogicAnalyzer: sobrescritas do buffer são contadas exatamente");
    check(stats.totalRecorded==stats.bufferedSamples+stats.overwritten+stats.cleared,
          "LogicAnalyzer: toda amostra fica retida, sobrescrita ou limpa");
    const IComponentModel::WireTap tap{0,0};
    const IComponentModel::WireLevels old{scheduler.nowNs()-50'000,true,false,false};
    analyzer.onWireLevels({std::span(&old,1),std::span(&tap,1),{},5,{}});
    check(analyzer.historyStats().clockRewinds==0 && analyzer.historyStats().totalRecorded==stats.totalRecorded,
          "LogicAnalyzer: lote de fio antigo não é confundido com retorno do relógio");
    scheduler.reset();
    check(analyzer.wantsResolvedSignalSample(0), "LogicAnalyzer: pede amostra imediata na nova época");
    analyzer.onResolvedSignalSample(0,std::span(&value,1));
    stats=analyzer.historyStats();
      check(stats.generation>priorGeneration && stats.fromSeq==stats.toSeq-1 && stats.sealedToSeq==stats.fromSeq,
            "LogicAnalyzer: primeira linha da geração nova permanece não confirmável");
    check(stats.clockRewinds==1 && stats.bufferedSamples==1 && stats.latestNs==0,
          "LogicAnalyzer: retorno real do Core limpa a época antiga e grava t=0");
    check(stats.totalRecorded==stats.bufferedSamples+stats.overwritten+stats.cleared,
          "LogicAnalyzer: conservação das amostras inclui a limpeza por rewind");
    analyzer.onWireLevels({{},std::span(&tap,1),{},5,{}});
    const uint32_t restored=1;
    analyzer.setState(reinterpret_cast<const uint8_t*>(&restored),sizeof(restored));
    check(analyzer.historyStats().bufferedSamples==0 && analyzer.historyStats().explicitResets==2,
          "LogicAnalyzer: restore escalar e configuração reiniciam o histórico explicitamente");
    value.elements={2};
    analyzer.onResolvedSignalSample(0,std::span(&value,1));
    std::array<uint8_t,4> latest{};analyzer.getTelemetryState(latest.data(),latest.size());
    uint32_t mask=0;std::memcpy(&mask,latest.data(),sizeof(mask));
    check(mask==1,"LogicAnalyzer: restore preserva o nível legado na zona de histerese");
    check(bindPropertyByName(analyzer.properties(),"signalChannels",std::string{}).applied &&
          analyzer.signalSubscriptions().size()==8 && analyzer.historyStats().bufferedSamples==0,
          "LogicAnalyzer: voltar aos canais legados também limpa a captura incompatível");
}

/** Prova a histerese de 2 limiares (porta de `LaChannel::voltChanged()`'s `thresholdR`/
 * `thresholdF` -- ver SimulIDE-dev real): entre os dois limiares (zona morta), o canal MANTÉM o
 * último nível em vez de oscilar -- evita transição falsa por ruído perto de um limiar único. */
void testLogicAnalyzerHysteresisHoldsStateInDeadZone() {
    GlobalPluginCache cache;
    SimulationSession session(cache);
    registerCommon(session.components());
    session.components().registerFactory("meters.logic_analyzer", [&session](const ComponentParams& p) {
        const auto pos = p.pins<8>();
        std::array<Pin, 8> pins{};
        for (size_t i = 0; i < 8; ++i) pins[i] = Pin{pos[i].id.empty() ? ("ch" + std::to_string(i)) : pos[i].id};
        return std::make_unique<components::LogicAnalyzer>(session.scheduler(), pins, p.property("thresholdRising", 3.0), p.property("thresholdFalling", 2.0));
    });
    session.components().registerFactory("sources.dc_voltage", [](const ComponentParams& p) {
        return std::make_unique<components::DcVoltageSource>(std::array<Pin, 2>{Pin{"p1"}, Pin{"p2"}}, p.property("voltage", 0.0));
    });

    const uint32_t analyzer = session.addComponent("meters.logic_analyzer", withProp("thresholdRising", 3.0));
    session.setProperty(analyzer, "thresholdFalling", PropertyValue{2.0});
    const uint32_t source = session.addComponent("sources.dc_voltage", withProp("voltage", 0.0));
    const uint32_t ground = session.addComponent("other.ground", {});
    session.connectWire(source, "p1", analyzer, "ch0");
    session.connectWire(source, "p2", ground, "pin");

    auto readCh0 = [&]() {
        session.scheduler().runUntil(session.scheduler().nowNs() + 60'000);
        for (int i = 0; i < 10 && session.settleStep(); ++i) {}
        const std::vector<uint8_t> state = session.getComponentState(analyzer);
        return (readU32(state, 0) & 1u) != 0;
    };

    check(readCh0() == false, "Histerese: 0V (abaixo dos dois limiares) comeca em baixo");

    session.setProperty(source, "voltage", PropertyValue{3.5});
    check(readCh0() == true, "Histerese: 3.5V (> limiar de subida 3.0V) vai para alto");

    session.setProperty(source, "voltage", PropertyValue{2.5});
    check(readCh0() == true, "Histerese: 2.5V (zona morta entre 2.0V e 3.0V) MANTEM alto, nao cai");

    session.setProperty(source, "voltage", PropertyValue{1.5});
    check(readCh0() == false, "Histerese: 1.5V (< limiar de queda 2.0V) vai para baixo");

    session.setProperty(source, "voltage", PropertyValue{2.5});
    check(readCh0() == false, "Histerese: 2.5V de novo (zona morta), agora vindo de baixo, MANTEM baixo");
}

} // namespace

/** Laço 4-20 mA típico SEM terra: fonte de 24 V, amperímetro quase ideal (1 µΩ = 1e6 S),
 * 250 Ω e 1 kΩ em série. Antes, ligar o G do osciloscópio sobre o resistor deixava o laço "quase
 * aterrado" por 1 GΩ: condicionamento ~1e15, o grupo inteiro era dado como singular e lido como
 * 0 V (amperímetro em zero, traço reto, HART mudo). O modo diferencial não toca o terra. */
void testOscopeOnFloatingLoopInBothInputModes() {
    for (const bool differential : {false, true}) {
        GlobalPluginCache cache;
        SimulationSession session(cache);
        registerCommon(session.components());
        session.components().registerFactory("sources.dc_voltage", [](const ComponentParams& p) {
            return std::make_unique<components::DcVoltageSource>(std::array<Pin, 2>{Pin{"p1"}, Pin{"p2"}}, p.property("voltage", 5.0));
        });
        session.components().registerFactory("meters.ampmeter", [](const ComponentParams& p) {
            return std::make_unique<components::Ampmeter>(std::array<Pin, 3>{Pin{"lPin"}, Pin{"rPin"}, Pin{"outPin"}},
                                                           p.property("resistance", 1e-6));
        });
        session.components().registerFactory("meters.oscope", [&session](const ComponentParams&) {
            return std::make_unique<components::Oscope>(
                session.scheduler(), std::array<Pin, 5>{Pin{"ch0"}, Pin{"ch1"}, Pin{"ch2"}, Pin{"ch3"}, Pin{"ref"}});
        });
        ComponentParams scopeParams;
        if (differential) scopeParams.properties["inputMode"] = std::string("differential");
        const uint32_t source = session.addComponent("sources.dc_voltage", withProp("voltage", 24.0));
        const uint32_t amp = session.addComponent("meters.ampmeter", {});
        const uint32_t r250 = session.addComponent("passive.resistor", withProp("resistance", 250.0));
        const uint32_t r1k = session.addComponent("passive.resistor", withProp("resistance", 1000.0));
        const uint32_t scope = session.addComponent("meters.oscope", scopeParams);
        session.connectWire(source, "p1", amp, "lPin");
        session.connectWire(amp, "rPin", r250, "p1");
        session.connectWire(r250, "p2", r1k, "p1");
        session.connectWire(r1k, "p2", source, "p2");
        if (differential) {
            session.connectWire(scope, "ch0", r250, "p1");
            session.connectWire(scope, "ch1", r250, "p2");
            session.connectWire(scope, "ch2", r1k, "p1");
            session.connectWire(scope, "ch3", r1k, "p2");
        } else {
            session.connectWire(scope, "ch0", r250, "p1");
            session.connectWire(scope, "ref", r250, "p2");
        }
        for (int i = 0; i < 10 && session.settleStep(); ++i) {}
        const std::vector<uint8_t> state = session.getComponentState(scope);
        if (differential) {
            check(std::get<std::string>(*session.propertyValueOf(scope, "inputMode")) == "differential",
                  "Oscope diferencial: a propriedade Entrada é hidratada ao reabrir");
            check(nearlyEqual(readF64(state, 0), 4.8, 1e-4), "Oscope diferencial: CH1 (1+ - 1-) = 4,8 V sobre 250 ohm do laço flutuante");
            check(nearlyEqual(readF64(state, 8), 19.2, 1e-4), "Oscope diferencial: CH2 (2+ - 2-) = 19,2 V sobre 1 kohm, ao mesmo tempo");
            check(readF64(state, 16) == 0.0 && readF64(state, 24) == 0.0, "Oscope diferencial: colunas 3 e 4 ficam em 0");
            // Laço parado em DC: nada é resolvido, mas a tela "Expande" precisa mostrar o nível
            // (amostra e retém). Antes o histórico ficava vazio e a janela abria sem traço.
            session.scheduler().runUntil(session.scheduler().nowNs() + 50'000'000);
            const std::vector<uint8_t> held = session.getComponentState(scope);
            const uint32_t heldCount = readU32(held, sizeof(double) * 4);
            const size_t lastSample = sizeof(double) * 4 + sizeof(uint32_t) + (heldCount - 1) * 16;
            check(heldCount > 200 && nearlyEqual(readF64(held, lastSample + 8), 4.8, 1e-4),
                  "Oscope: em regime DC o histórico continua sendo preenchido com o nível (amostra e retém)");
        } else {
            check(nearlyEqual(readF64(state, 0), 4.8, 1e-4),
                  "Oscope convencional: G sobre o resistor de um laço sem terra mede 4,8 V (antes: grupo singular, 0 V)");
        }
        checkCurrent(session, amp, 24.0 / 1250.0, 1e-7, differential ? "Oscope diferencial: laço continua com 19,2 mA"
                                                                       : "Oscope convencional: laço continua com 19,2 mA");
    }
}

int main() {
    testBatteryDividesVoltageWithInternalResistance();
    testRailForcesFixedVoltageReferencedToGround();
    testFixedVoltOnOff();
    testVoltSourceReflectsValueProperty();
    testCurrSourceDrivesKnownCurrentThroughResistor();
    testCsourceVoltageControlledCurrentSource();
    testAmpmeterMeasuresSeriesCurrentAndForwardsToOutputPin();
    testClockTogglesOverTime();
    testWaveGenSquareWaveOutputsExpectedVoltageAndCurrent();
    testSourceSamplesAreSoftLockstepEvents();
    testOscopeRecordsTimestampedHistoryWithWraparound();
    testOscopeOnFloatingLoopInBothInputModes();
    testInstrumentChannelUsesNamedTunnelWithPhysicalWirePrecedence();
    testLogicAnalyzerRecordsTimestampedHistory();
    testLogicAnalyzerAccountsForWrapRestoreAndOldWireBatches();
    testLogicAnalyzerSealsRowsBeforeAcknowledgement();
    testOscopeAcquisitionKeepsWireLeadAndDetectsActualRewind();
    testLosslessSeriesHoldGlobalTimeUntilAcknowledged();
    testLogicAnalyzerHysteresisHoldsStateInDeadZone();

    if (failures == 0) {
        std::printf("\nTodos os testes de Fontes/Medidores SimulIDE passaram.\n");
        return 0;
    }
    std::fprintf(stderr, "\n%d teste(s) FALHARAM.\n", failures);
    return 1;
}
