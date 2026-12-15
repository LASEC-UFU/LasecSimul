// Prova que SimulationSession::resolveI2cTransferUnlocked resolve a topologia corretamente pro
// fast path de I2C (docs/39-i2c-mttcg-throughput-ceiling-2026-08-26.md secao 9): acha o pino SDA
// via IMcuAdapter::resolveI2cPinIndex (chip-especifico), acha o no eletrico via
// Netlist/topologia (chip-neutro), e so' usa o fast path quando todo componente no mesmo no' e'
// I2C-capaz ou de um tipo explicitamente transparente (resistor/tunel) -- caso contrario cai
// pro caminho eletrico (handled=false). Usa um IMcuAdapter e um IComponentModel de teste, sem
// QEMU/plugin nativo real -- isola exatamente a logica de roteamento que esta sessao adicionou
// O contrato de mailbox QEMU/Core é validado separadamente em QemuArenaBridgeTest.
#include <cstdio>
#include <array>
#include <optional>
#include <string>
#include <vector>
#include "lasecsimul/IMcuAdapter.hpp"
#include "lasecsimul/Types.hpp"
#include "mcu/McuI2cWire.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "session/SimulationSession.hpp"

using namespace lasecsimul;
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

/** Pino 0 = "sda", pino 1 = "scl" -- resolveI2cPinIndex(bus=0,...) sempre devolve esses indices
 * fixos (sem GPIO matrix de verdade: o objetivo aqui e' testar SimulationSession, nao o adaptador
 * concreto do ESP32, ja' validado por compilacao + inspecao). Qualquer bus != 0 devolve nullopt,
 * pra provar que "chip sem roteamento pra este barramento" cai pro fallback como documentado. */
class FakeMcuAdapter final : public IMcuAdapter {
public:
    const char* chipId() const override { return "test.fake_mcu"; }
    QemuLaunchSpec buildLaunchArgs(std::string_view) const override { return {}; }
    std::span<const MemoryRegion> memoryRegions() const override { return {}; }
    std::span<const PinMapping> pinMap() const override { return m_pinMap; }
    std::vector<std::unique_ptr<QemuModule>> createModules() const override { return {}; }
    std::optional<uint32_t> resolveI2cPinIndex(uint32_t bus, bool sda) const override {
        if (bus != 0) return std::nullopt;
        return sda ? 0u : 1u;
    }

private:
    std::vector<PinMapping> m_pinMap{PinMapping{"sda", ModuleKind::Gpio, 0, 0},
                                     PinMapping{"scl", ModuleKind::Gpio, 0, 1},
                                     PinMapping{"other", ModuleKind::Gpio, 0, 2}};
};

/** Componente I2C-capaz de teste: confirma endereco 0x42, devolve um byte fixo em leitura, grava
 * o ultimo payload de escrita recebido (pra provar que o transfer chegou intacto). */
class FakeI2cDevice final : public IComponentModel {
public:
    explicit FakeI2cDevice(Pin) {}

    const char* typeId() const override { return "test.fake_i2c_device"; }
    std::span<Pin> pins() override { return m_pins; }
    void stamp(MnaMatrixView&) override {}
    void postStep(uint64_t) override {}
    bool supportsI2cTransfer() const override { return true; }
    std::optional<uint32_t> i2cPinIndex(bool sda) const override { return sda ? 0u : 1u; }
    I2cTransferResult transferI2c(const I2cTransfer& transfer) override {
        I2cTransferResult result{};
        result.handled = true;
        result.firstNack = UINT32_MAX;
        if (transfer.address != 0x42) return result; // addressAck fica false -- NACK real.
        result.addressAck = true;
        if (transfer.read) {
            result.rxSize = 1;
            if (transfer.rxData && transfer.rxSize > 0) transfer.rxData[0] = 0xAB;
        } else {
            lastWriteSize = transfer.txSize;
            if (transfer.txSize > 0) lastWriteByte = transfer.txData[0];
        }
        return result;
    }
    size_t getState(uint8_t*, size_t) const override { return 0; }
    void setState(const uint8_t*, size_t) override {}
    std::vector<PropertyDescriptor> propertyDescriptors() override { return {}; }

    uint32_t lastWriteSize = 0;
    uint8_t lastWriteByte = 0;

private:
    std::array<Pin, 2> m_pins{Pin{"sda"}, Pin{"scl"}};
};

/** Sem `supportsI2cTransfer` nem tipo transparente -- representa "qualquer coisa desconhecida no
 * mesmo no'" (capacitor, componente ativo sem suporte, etc.) que deve forcar fallback. */
class FakeOpaqueComponent final : public IComponentModel {
public:
    explicit FakeOpaqueComponent(Pin pin) : m_pin(std::move(pin)) {}
    const char* typeId() const override { return "test.fake_opaque"; }
    std::span<Pin> pins() override { return {&m_pin, 1}; }
    void stamp(MnaMatrixView&) override {}
    void postStep(uint64_t) override {}
    size_t getState(uint8_t*, size_t) const override { return 0; }
    void setState(const uint8_t*, size_t) override {}
    std::vector<PropertyDescriptor> propertyDescriptors() override { return {}; }

private:
    Pin m_pin;
};

/** typeId igual a um tipo embutido real (`isI2cFastPathTransparentUnlocked` só olha a string, ver
 * SimulationSession.cpp) mas SEM nenhum comportamento elétrico de verdade -- este teste não
 * registra `passive.resistor`/`other.ground` de produção (exigiria os headers/construtores reais
 * de components::Resistor/Ground só pra um typeId; não é o que está sob teste aqui). Um pino só,
 * nome configurável, pra caber tanto no papel de resistor (2 pinos numa rede real) quanto terra
 * (1 pino) sem precisar de duas classes. */
class FakeTransparentComponent final : public IComponentModel {
public:
    FakeTransparentComponent(const char* typeId, Pin pin) : m_typeId(typeId), m_pin(std::move(pin)) {}
    const char* typeId() const override { return m_typeId; }
    std::span<Pin> pins() override { return {&m_pin, 1}; }
    void stamp(MnaMatrixView&) override {}
    void postStep(uint64_t) override {}
    size_t getState(uint8_t*, size_t) const override { return 0; }
    void setState(const uint8_t*, size_t) override {}
    std::vector<PropertyDescriptor> propertyDescriptors() override { return {}; }

private:
    const char* m_typeId;
    Pin m_pin;
};

I2cTransfer makeWrite(uint8_t address, const uint8_t* data, uint32_t size) {
    I2cTransfer transfer{};
    transfer.address = address;
    transfer.read = false;
    transfer.start = true;
    transfer.stop = true;
    transfer.txData = data;
    transfer.txSize = size;
    return transfer;
}

void testFastPathRoutesToConnectedDevice() {
    plugins::GlobalPluginCache cache;
    SimulationSession session(cache);
    session.mcus().registerFactory("test.fake_mcu", [] { return std::make_unique<FakeMcuAdapter>(); });
    FakeI2cDevice* devicePtr = nullptr;
    session.components().registerFactory("test.fake_i2c_device", [&devicePtr](const registry::ComponentParams&) {
        auto instance = std::make_unique<FakeI2cDevice>(Pin{"sda"});
        devicePtr = instance.get();
        return instance;
    });

    const uint32_t mcuIndex = session.addComponent("test.fake_mcu", {});
    const uint32_t deviceIndex = session.addComponent("test.fake_i2c_device", {});
    session.connectWire(mcuIndex, "sda", deviceIndex, "sda");
    session.connectWire(mcuIndex, "scl", deviceIndex, "scl");
    for (int i = 0; i < 10 && session.settleStep(); ++i) {}

    const uint8_t payload = 0x99;
    const I2cTransferResult wrongAddress = session.resolveI2cTransferForTesting(mcuIndex, 0, makeWrite(0x10, &payload, 1));
    check(wrongAddress.handled, "endereco errado: fast path resolve (handled=true)");
    check(!wrongAddress.addressAck, "endereco errado: sem ACK (NACK definitivo, nao fallback)");

    const I2cTransferResult rightAddress = session.resolveI2cTransferForTesting(mcuIndex, 0, makeWrite(0x42, &payload, 1));
    check(rightAddress.handled, "endereco certo: fast path resolve");
    check(rightAddress.addressAck, "endereco certo: ACK do dispositivo conectado");
    check(devicePtr->lastWriteSize == 1 && devicePtr->lastWriteByte == payload,
          "payload chega intacto ao dispositivo (mesmo objeto, sem QEMU real)");

    const I2cTransferResult unknownBus = session.resolveI2cTransferForTesting(mcuIndex, 1, makeWrite(0x42, &payload, 1));
    check(!unknownBus.handled, "barramento sem roteamento do adaptador -> fallback (handled=false)");
}

void testFastPathFallsBackWithOpaqueComponentOnBus() {
    plugins::GlobalPluginCache cache;
    SimulationSession session(cache);
    session.mcus().registerFactory("test.fake_mcu", [] { return std::make_unique<FakeMcuAdapter>(); });
    session.components().registerFactory("test.fake_i2c_device", [](const registry::ComponentParams&) {
        return std::make_unique<FakeI2cDevice>(Pin{"sda"});
    });
    session.components().registerFactory("test.fake_opaque", [](const registry::ComponentParams&) {
        return std::make_unique<FakeOpaqueComponent>(Pin{"sda"});
    });

    const uint32_t mcuIndex = session.addComponent("test.fake_mcu", {});
    const uint32_t deviceIndex = session.addComponent("test.fake_i2c_device", {});
    const uint32_t opaqueIndex = session.addComponent("test.fake_opaque", {});
    session.connectWire(mcuIndex, "sda", deviceIndex, "sda");
    session.connectWire(mcuIndex, "scl", deviceIndex, "scl");
    session.connectWire(mcuIndex, "sda", opaqueIndex, "sda");
    for (int i = 0; i < 10 && session.settleStep(); ++i) {}

    const uint8_t payload = 0x01;
    const I2cTransferResult result = session.resolveI2cTransferForTesting(mcuIndex, 0, makeWrite(0x42, &payload, 1));
    check(!result.handled,
          "componente desconhecido (nao I2C-capaz, nao transparente) no mesmo no' forca fallback eletrico");
}

/** Dois I2C do mesmo chip ligados entre si: o dispositivo na frente nao esconde o outro controlador. */
void testFastPathFallsBackWithAnotherPinOfTheChipOnBus() {
    for (const char* line : {"sda", "scl"}) {
        plugins::GlobalPluginCache cache;
        SimulationSession session(cache);
        session.mcus().registerFactory("test.fake_mcu", [] { return std::make_unique<FakeMcuAdapter>(); });
        session.components().registerFactory("test.fake_i2c_device", [](const registry::ComponentParams&) {
            return std::make_unique<FakeI2cDevice>(Pin{"sda"});
        });
        const uint32_t mcuIndex = session.addComponent("test.fake_mcu", {});
        const uint32_t deviceIndex = session.addComponent("test.fake_i2c_device", {});
        session.connectWire(mcuIndex, "sda", deviceIndex, "sda");
        session.connectWire(mcuIndex, "scl", deviceIndex, "scl");
        session.connectWire(mcuIndex, line, mcuIndex, "other");
        for (int i = 0; i < 10 && session.settleStep(); ++i) {}
        const uint8_t payload = 0x01;
        check(!session.resolveI2cTransferForTesting(mcuIndex, 0, makeWrite(0x42, &payload, 1)).handled,
              "outro pino do mesmo chip no barramento leva a transacao ao circuito");
    }
}

void testFastPathRequiresBothBusWires() {
    plugins::GlobalPluginCache cache;
    SimulationSession session(cache);
    session.mcus().registerFactory("test.fake_mcu", [] { return std::make_unique<FakeMcuAdapter>(); });
    session.components().registerFactory("test.fake_i2c_device", [](const registry::ComponentParams&) {
        return std::make_unique<FakeI2cDevice>(Pin{"sda"});
    });

    const uint32_t mcuIndex = session.addComponent("test.fake_mcu", {});
    const uint32_t deviceIndex = session.addComponent("test.fake_i2c_device", {});
    session.connectWire(mcuIndex, "sda", deviceIndex, "sda");
    for (int i = 0; i < 10 && session.settleStep(); ++i) {}

    const uint8_t payload = 0x55;
    const I2cTransferResult result =
        session.resolveI2cTransferForTesting(mcuIndex, 0, makeWrite(0x42, &payload, 1));
    check(!result.handled,
          "dispositivo ligado apenas em SDA, sem SCL correspondente, força fallback elétrico");
}

void testFastPathIgnoresTransparentComponents() {
    plugins::GlobalPluginCache cache;
    SimulationSession session(cache);
    session.mcus().registerFactory("test.fake_mcu", [] { return std::make_unique<FakeMcuAdapter>(); });
    FakeI2cDevice* devicePtr = nullptr;
    session.components().registerFactory("test.fake_i2c_device", [&devicePtr](const registry::ComponentParams&) {
        auto instance = std::make_unique<FakeI2cDevice>(Pin{"sda"});
        devicePtr = instance.get();
        return instance;
    });

    session.components().registerFactory("passive.resistor", [](const registry::ComponentParams&) {
        return std::make_unique<FakeTransparentComponent>("passive.resistor", Pin{"sda"});
    });
    session.components().registerFactory("connectors.tunnel", [](const registry::ComponentParams&) {
        return std::make_unique<FakeTransparentComponent>("connectors.tunnel", Pin{"sda"});
    });

    const uint32_t mcuIndex = session.addComponent("test.fake_mcu", {});
    const uint32_t deviceIndex = session.addComponent("test.fake_i2c_device", {});
    const uint32_t pullupIndex = session.addComponent("passive.resistor", {});
    const uint32_t tunnelIndex = session.addComponent("connectors.tunnel", {});
    // Todos os quatro pinos "sda" no MESMO nó -- não modela um pull-up de verdade eletricamente
    // (não é o que está sob teste), só prova que a PRESENÇA desses typeIds no nó não bloqueia o
    // fast path.
    session.connectWire(mcuIndex, "sda", deviceIndex, "sda");
    session.connectWire(mcuIndex, "scl", deviceIndex, "scl");
    session.connectWire(mcuIndex, "sda", pullupIndex, "sda");
    session.connectWire(mcuIndex, "sda", tunnelIndex, "sda");
    for (int i = 0; i < 10 && session.settleStep(); ++i) {}

    const uint8_t payload = 0x02;
    const I2cTransferResult result = session.resolveI2cTransferForTesting(mcuIndex, 0, makeWrite(0x42, &payload, 1));
    check(result.handled && result.addressAck,
          "resistor e tunel no mesmo no' nao impedem o fast path (tipos transparentes)");
}

/** Instrumento que só olha o fio (IComponentModel::samplesWires): guarda os níveis que recebeu. */
class FakeWireSampler final : public IComponentModel {
public:
    const char* typeId() const override { return "test.fake_wire_sampler"; }
    std::span<Pin> pins() override { return m_pins; }
    void stamp(MnaMatrixView&) override {}
    void postStep(uint64_t) override {}
    bool samplesWires(uint32_t) const override { return true; }
    void onWireLevels(const WireSignals& wires) override {
        if (wires.levels.empty()) ++returnsToNode;
        bothTaps = bothTaps && wires.clockTaps.size() == 1 && wires.dataTaps.size() == 1 &&
                   wires.clockTaps[0].channel == 1 && wires.dataTaps[0].channel == 0;
        levels.insert(levels.end(), wires.levels.begin(), wires.levels.end());
    }
    size_t getState(uint8_t*, size_t) const override { return 0; }
    void setState(const uint8_t*, size_t) override {}
    std::vector<PropertyDescriptor> propertyDescriptors() override { return {}; }

    std::vector<WireLevels> levels;
    int returnsToNode = 0;
    bool bothTaps = true;

private:
    std::array<Pin, 2> m_pins{Pin{"d0"}, Pin{"d1"}};
};

/** O que um decodificador de I2C lê nas bordas: "S 84+ 99+ P" (+ confirmado, - não). */
std::string decodeI2c(const std::vector<IComponentModel::WireLevels>& levels) {
    std::string out;
    bool scl = true, sda = true;
    int bits = 0;
    unsigned shift = 0;
    uint64_t before = 0;
    for (const IComponentModel::WireLevels& level : levels) {
        if (level.timestampNs < before) return "tempo para tras";
        before = level.timestampNs;
        if (scl && level.clock && sda != level.data) {
            out += level.data ? "P " : "S ";
            bits = 0;
            shift = 0;
        } else if (!scl && level.clock) {
            if (bits < 8) {
                shift = (shift << 1) | (level.data ? 1u : 0u);
                ++bits;
            } else {
                char text[8];
                std::snprintf(text, sizeof(text), "%02X%c ", shift & 0xFFu, level.data ? '-' : '+');
                out += text;
                bits = 0;
                shift = 0;
            }
        }
        scl = level.clock;
        sda = level.data;
    }
    if (!out.empty()) out.pop_back();
    return out;
}

void testWireLevelsOfEachTransfer() {
    mcu::McuI2cWire wire;
    const uint8_t payload[] = {0x99, 0x0F, 0xF0};
    I2cTransfer write = makeWrite(0x42, payload, 3);
    write.periodNs = 10'000;
    I2cTransferResult ok{};
    ok.handled = ok.addressAck = true;
    wire.append(write, ok, /*wireStop=*/true, /*lastReadNack=*/true, 1'000'000);
    check(decodeI2c(wire.levels) == "S 84+ 99+ 0F+ F0+ P", "escrita: START, endereco, dados confirmados e STOP");
    check(wire.levels.front().timestampNs == 1'000'000 && !wire.held, "escrita: comeca no instante do pedido e solta o barramento");
    // START + 4 bytes de 9 bits + STOP, um periodo de cada, como o periferico cobra do firmware.
    check(wire.levels.back().timestampNs <= 1'000'000 + (1 + 4 * 9 + 1) * 10'000, "escrita: cabe no tempo que o periferico cobra");

    wire = {};
    I2cTransferResult nack = ok;
    nack.firstNack = 1;
    wire.append(write, nack, true, true, 0);
    check(decodeI2c(wire.levels) == "S 84+ 99+ 0F- P", "byte sem confirmacao: o mestre para nele e manda STOP");

    wire = {};
    I2cTransferResult absent{};
    absent.handled = true;
    absent.firstNack = 0;
    wire.append(write, absent, true, true, 0);
    check(decodeI2c(wire.levels) == "S 84- P", "endereco sem resposta: so' ele vai ao fio");

    // Leitura de registrador do ESP-IDF: escreve o numero (sem STOP), START repetido, le' dois bytes em duas listas.
    wire = {};
    const uint8_t reg[] = {0x3B};
    I2cTransfer select = makeWrite(0x68, reg, 1);
    select.periodNs = 2'500;
    wire.append(select, ok, /*wireStop=*/false, true, 0);
    check(wire.held && !wire.levels.back().clock, "sem STOP: SCL fica baixo");
    uint8_t rx[] = {0x12, 0xAB};
    I2cTransfer read{};
    read.address = 0x68;
    read.read = read.start = true;
    read.periodNs = 2'500;
    read.rxData = rx;
    read.rxSize = 1;
    I2cTransferResult readOk = ok;
    readOk.rxSize = 1;
    wire.append(read, readOk, /*wireStop=*/false, /*lastReadNack=*/false, 60'000);
    read.start = false;
    read.rxData = rx + 1;
    wire.append(read, readOk, /*wireStop=*/true, /*lastReadNack=*/true, 120'000);
    check(decodeI2c(wire.levels) == "S D0+ 3B+ S D1+ 12+ AB- P", "START repetido e continuacao da leitura");

    // O controlador que o firmware anda byte a byte (STM32): cada passo e' uma transferencia.
    wire = {};
    uint64_t at = 1'000;
    const auto step = [&](I2cTransfer transfer, bool stop, bool nack, uint64_t takes) {
        transfer.periodNs = 10'000;
        wire.append(transfer, transfer.read && transfer.rxSize ? readOk : ok, stop, nack, at);
        at += takes;
    };
    I2cTransfer start{}, address = makeWrite(0x68, nullptr, 0), data = makeWrite(0x68, reg, 1), stop{};
    start.start = start.startOnly = true;
    address.startSent = true;
    data.start = false;
    stop.address = 0x68;
    stop.start = false; // so' o STOP: sem START nem endereco (o padrao de I2cTransfer e' com START)
    read.start = false;
    I2cTransfer readAddress = address;
    readAddress.read = true;
    step(start, false, true, 5'000);
    check(wire.levels.size() == 2 && !wire.levels[0].data && wire.levels[0].clock && wire.levels[1].timestampNs == 6'000,
          "START: SDA cai no instante do pedido, SCL meio periodo depois");
    step(address, false, true, 90'000);
    step(data, false, true, 90'000);
    step(start, false, true, 15'000);
    step(readAddress, false, true, 90'000);
    read.rxData = rx;
    step(read, false, false, 90'000);
    read.rxData = rx + 1;
    step(read, false, true, 90'000);
    step(stop, true, false, 10'000);
    const std::string stepByStep = decodeI2c(wire.levels);
    check(stepByStep == "S D0+ 3B+ S D1+ 12+ AB- P", "passo a passo: a mesma transacao no fio");
    if (stepByStep != "S D0+ 3B+ S D1+ 12+ AB- P") std::printf("  passo a passo, no fio: %s\n", stepByStep.c_str());
    check(wire.levels.back().timestampNs <= at && !wire.held, "passo a passo: no tempo que o periferico cobra");
}

/** docs/35-bug-bordas-esp32-displays-2026-10-28.md: um instrumento no barramento precisa ver as bordas. Os que
 * so' olham o fio as recebem reconstruidas e a transferencia continua direta; qualquer outro a leva ao circuito. */
void testInstrumentsSeeTheReconstructedBus() {
    plugins::GlobalPluginCache cache;
    SimulationSession session(cache);
    session.mcus().registerFactory("test.fake_mcu", [] { return std::make_unique<FakeMcuAdapter>(); });
    session.components().registerFactory("test.fake_i2c_device", [](const registry::ComponentParams&) {
        return std::make_unique<FakeI2cDevice>(Pin{"sda"});
    });
    FakeWireSampler* sampler = nullptr;
    session.components().registerFactory("test.fake_wire_sampler", [&sampler](const registry::ComponentParams&) {
        auto instance = std::make_unique<FakeWireSampler>();
        sampler = instance.get();
        return instance;
    });
    session.components().registerFactory("test.fake_opaque", [](const registry::ComponentParams&) {
        return std::make_unique<FakeOpaqueComponent>(Pin{"sda"});
    });

    const uint32_t mcuIndex = session.addComponent("test.fake_mcu", {});
    const uint32_t deviceIndex = session.addComponent("test.fake_i2c_device", {});
    const uint32_t samplerIndex = session.addComponent("test.fake_wire_sampler", {});
    session.connectWire(mcuIndex, "sda", deviceIndex, "sda");
    session.connectWire(mcuIndex, "scl", deviceIndex, "scl");
    session.connectWire(mcuIndex, "sda", samplerIndex, "d0");
    session.connectWire(mcuIndex, "scl", samplerIndex, "d1");
    session.scheduler().runUntil(1'000);

    const uint8_t payload = 0x04;
    I2cTransfer transfer = makeWrite(0x42, &payload, 1);
    transfer.periodNs = 10'000;
    const I2cTransferResult direct = session.resolveI2cTransferForTesting(mcuIndex, 0, transfer);
    check(direct.handled && direct.addressAck, "com instrumento no barramento a transferencia continua direta");
    session.scheduler().runUntil(101'000); // no meio: o instrumento so' ve o que ja' passou
    check(!sampler->levels.empty() && sampler->levels.back().timestampNs <= 101'000 && sampler->returnsToNode == 0,
          "instrumento: so' os niveis ate' o tempo simulado");
    session.scheduler().runUntil(400'000);
    check(decodeI2c(sampler->levels) == "S 84+ 04+ P", "instrumento: le' no fio a transacao inteira");
    check(sampler->bothTaps, "instrumento: SCL e SDA chegam aos canais certos");
    check(sampler->returnsToNode == 1, "instrumento: volta ao no' depois do STOP");

    const uint32_t opaqueIndex = session.addComponent("test.fake_opaque", {});
    session.connectWire(mcuIndex, "scl", opaqueIndex, "sda");
    session.scheduler().runUntil(500'000);
    const I2cTransferResult result = session.resolveI2cTransferForTesting(mcuIndex, 0, transfer);
    check(!result.handled, "a mudanca do barramento refaz a analise guardada: componente opaco em SCL leva ao circuito");
}

void testFastPathDefinitiveNackWithNothingConnected() {
    plugins::GlobalPluginCache cache;
    SimulationSession session(cache);
    session.mcus().registerFactory("test.fake_mcu", [] { return std::make_unique<FakeMcuAdapter>(); });

    const uint32_t mcuIndex = session.addComponent("test.fake_mcu", {});
    for (int i = 0; i < 10 && session.settleStep(); ++i) {}

    const uint8_t payload = 0x03;
    const I2cTransferResult result = session.resolveI2cTransferForTesting(mcuIndex, 0, makeWrite(0x42, &payload, 1));
    check(result.handled, "barramento sem nenhum dispositivo: fast path ainda resolve (handled=true)");
    check(!result.addressAck, "barramento vazio: NACK definitivo, nao fallback pro eletrico");
}

} // namespace

int main() {
    testFastPathRoutesToConnectedDevice();
    testFastPathFallsBackWithOpaqueComponentOnBus();
    testFastPathFallsBackWithAnotherPinOfTheChipOnBus();
    testFastPathRequiresBothBusWires();
    testFastPathIgnoresTransparentComponents();
    testWireLevelsOfEachTransfer();
    testInstrumentsSeeTheReconstructedBus();
    testFastPathDefinitiveNackWithNothingConnected();
    if (failures == 0) {
        std::printf("OK: fast path de I2C resolve topologia corretamente.\n");
        return 0;
    }
    std::fprintf(stderr, "FALHAS: %d\n", failures);
    return 1;
}
