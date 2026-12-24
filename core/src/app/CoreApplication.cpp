#include "CoreApplication.hpp"
#include "CheckedMcuGroupIpc.hpp"
#include "mcu/lqemu/CheckedMcuFactory.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include "../ipc/IpcServer.hpp"
#include "InstrumentHistoryFilter.hpp"
#include "../ipc/Protocol.hpp"
#include "../ipc/ResponseEncoding.hpp"
#include "../plugins/GlobalPluginCache.hpp"
#include "../registry/PropertyJson.hpp"
#include "../registry/SubcircuitRegistry.hpp"
#include "lasecsimul/PropertyDefinition.hpp"
#include "lasecsimul/CausalTrace.hpp"
#include "../session/SimulationSession.hpp"
#include "../components/SimulideBuiltins.hpp"
#include "../components/active/Diode.hpp"
#include "../components/active/OpAmp.hpp"
#include "../components/active/Comparator.hpp"
#include "../components/active/AnalogMux.hpp"
#include "../components/active/DiodeLegArray.hpp"
#include "../components/passive/ResistorArray.hpp"
#include "../components/outputs/StepperWindings.hpp"
#include "../components/switches/Keypad.hpp"
#include "../components/meters/Ampmeter.hpp"
#include "../components/meters/Voltmeter.hpp"
#include "../components/meters/FreqMeter.hpp"
#include "../components/meters/LogicAnalyzer.hpp"
#include "../components/meters/Oscope.hpp"
#include "../components/outputs/AudioOut.hpp"
#include "../components/meters/Probe.hpp"
#include "../components/sources/Battery.hpp"
#include "../components/sources/Clock.hpp"
#include "../components/sources/Csource.hpp"
#include "../components/sources/CurrSource.hpp"
#include "../components/sources/FixedVolt.hpp"
#include "../components/sources/Rail.hpp"
#include "../components/sources/VoltSource.hpp"
#include "../components/sources/WaveGen.hpp"
#include "../components/connectors/SignalTunnel.hpp"
#include "../components/control/SignalMathBlock.hpp"
#include "../components/control/ManualSignalSlider.hpp"
#include "../components/control/SignalConstant.hpp"
#include "../python/PythonProgramBlock.hpp"
#include "../components/blocks/LibraryBlock.hpp"
#include "../components/connectors/Tunnel.hpp"
#include "../components/connectors/Bus.hpp"
#include "../components/logic/Button.hpp"
#include "../components/bridges/SignalBridges.hpp"
#include "../components/logic/AdcDac.hpp"
#include "../components/other/Ground.hpp"
#include "../components/passive/Capacitor.hpp"
#include "../components/passive/Inductor.hpp"
#include "../components/passive/Resistor.hpp"
#include "../components/sources/DcVoltageSource.hpp"
#include "../fpga/FpgaComponent.hpp"
#include "../fpga/GhdlBackend.hpp"
#include "../protocols/IndustrialProtocolComponents.hpp"
#include "../protocols/HartCommunicationComponent.hpp"
#include "../protocols/HartModemComponent.hpp"
#include <nlohmann/json.hpp>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <type_traits>
#include <filesystem>
#include <functional>
#include <fstream>
#include <memory>
#include <string>
#include <unordered_set>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace lasecsimul::app {

using namespace lasecsimul;
using namespace lasecsimul::registry;
using namespace lasecsimul::plugins;
using namespace lasecsimul::session;
using namespace lasecsimul::ipc;

// ── impl ───────────────────────────────────────────────────────────────────────

struct CoreApplication::Impl {
    CoreConfig config;
    GlobalPluginCache pluginCache;
    resources::ResourceGovernor resourceGovernor;
    std::shared_ptr<protocols::VirtualIndustrialBus> protocolBus;
    SimulationSession session;
    IpcServer ipcServer;

    explicit Impl(CoreConfig cfg)
        : config(std::move(cfg))
        , resourceGovernor(config.resourceProfile)
        , protocolBus(std::make_shared<protocols::VirtualIndustrialBus>())
        , session(pluginCache, 1024, resourceGovernor)
        , ipcServer(config.pipeName, resourceGovernor.budget().telemetryQueueBytes) {}
};

// ── componentes built-in ───────────────────────────────────────────────────────

namespace {

/** Registra a factory (`reg`) E a metadata estática (`metadata` — `ComponentMetadataRegistry`, a
 * mesma usada por plugins via `GlobalPluginCache::loadLibrary`) de um typeId num só lugar, pra nunca ficar
 * uma sem a outra. `pins` vazio é seguro pra built-in: nenhum handler IPC lê `ComponentMetadata::pins`
 * hoje, só a Webview decide layout de pino (`componentSymbols.ts`). */
Pin makePinOr(const Pin& source, const char* fallbackId) {
    Pin pin = source;
    if (pin.id.empty()) pin.id = fallbackId;
    return pin;
}

std::array<Pin, 2> makePins2(const ComponentParams& p, const char* a = "pin-1", const char* b = "pin-2") {
    const auto pos = p.pins<2>();
    return {makePinOr(pos[0], a), makePinOr(pos[1], b)};
}

/** Electrical terminals picked by name: the Signal<->MNA bridges list their signal port first in the catalog
 * (`command`/`value`, then `p`, `n`), so a palette instance receives all three while a subcircuit child
 * receives only its wired terminals -- by position, `p`/`n` would be the signal port and `p`. */
std::array<Pin, 2> makeNamedPins2(const ComponentParams& p, const char* a, const char* b) {
    const auto named = [&](const char* id) -> std::optional<Pin> {
        for (const Pin& pin : p.pinList) if (pin.id == id) return pin;
        return std::nullopt;
    };
    const auto first = named(a);
    const auto second = named(b);
    if (first && second) return {*first, *second};
    return makePins2(p, a, b);
}

std::array<Pin, 3> makePins3(const ComponentParams& p, const char* a = "pin-1", const char* b = "pin-2",
                             const char* c = "pin-3") {
    const auto pos = p.pins<3>();
    return {makePinOr(pos[0], a), makePinOr(pos[1], b), makePinOr(pos[2], c)};
}

/** Layout fixo de 9 pinos do ADC/DAC (`logic.adc`/`logic.dac`, ver `components/logic/AdcDac.hpp`):
 * `ids[0..8]` na ORDEM exata que a classe espera (ADC: "in","d0".."d7"; DAC: "d0".."d7","out"). */
std::array<Pin, 9> makePins9(const ComponentParams& p, const std::array<const char*, 9>& ids) {
    std::array<Pin, 9> pins{};
    const auto& pinList = p.pinList;
    for (size_t i = 0; i < 9; ++i) pins[i] = makePinOr(i < pinList.size() ? pinList[i] : Pin{}, ids[i]);
    return pins;
}

std::vector<Pin> makePinVector(const ComponentParams& p, size_t count) {
    std::vector<Pin> pins;
    pins.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        Pin pin = i < p.pinList.size() ? p.pinList[i] : Pin{};
        if (pin.id.empty()) pin.id = "pin-" + std::to_string(i + 1);
        pins.push_back(std::move(pin));
    }
    return pins;
}

/** Nome pt-BR / en de cada bloco de controle, na MESMA ordem e vocabulário de
 * `SignalMathBlock::signalMathTypeIds()` -- a lista de tipos continua sendo uma só (lá), aqui só o
 * rótulo de catálogo. */
const std::unordered_map<std::string_view, std::pair<const char*, const char*>>& controlBlockNames() {
    static const std::unordered_map<std::string_view, std::pair<const char*, const char*>> kNames{
        {"control.gain", {"Ganho", "Gain"}},
        {"control.sum", {"Soma", "Sum"}},
        {"control.product", {"Produto", "Product"}},
        {"control.subtract", {"Subtração", "Subtract"}},
        {"control.divide", {"Divisão", "Divide"}},
        {"control.bias", {"Bias", "Bias"}},
        {"control.integrator", {"Integrador", "Integrator"}},
        {"control.filtered_derivative", {"Derivada Filtrada", "Filtered Derivative"}},
        {"control.unit_delay", {"Atraso Unitário", "Unit Delay"}},
        {"control.dead_time", {"Tempo Morto", "Dead Time"}},
        {"control.first_order", {"Primeira Ordem", "First Order"}},
        {"control.second_order", {"Segunda Ordem", "Second Order"}},
        {"control.lead_lag", {"Lead-Lag", "Lead-Lag"}},
        {"control.fopdt", {"FOPDT", "FOPDT"}},
        {"control.transfer_function", {"Função de Transferência", "Transfer Function"}},
        {"control.state_space", {"Espaço de Estados SISO", "SISO State Space"}},
        {"control.accumulator", {"Acumulador", "Accumulator"}},
        {"control.valve_characteristic", {"Característica de Válvula", "Valve Characteristic"}},
        {"control.saturation", {"Saturação", "Saturation"}},
        {"control.limiter", {"Limitador", "Limiter"}},
        {"control.deadband", {"Banda Morta", "Deadband"}},
        {"control.hysteresis", {"Histerese", "Hysteresis"}},
        {"control.stiction", {"Atrito Estático", "Stiction"}},
        {"control.rate_limiter", {"Limitador de Taxa", "Rate Limiter"}},
        {"control.pid", {"PID", "PID"}},
        {"control.calc_expression", {"Expressão de Cálculo", "Calc Expression"}},
        {"control.probe", {"Ponta de Prova", "Probe"}},
        {"control.process", {"Processo", "Process"}},
        {"process.accumulator", {"Acumulador", "Accumulator"}},
    };
    return kNames;
}

std::string controlBlockDisplayName(std::string_view typeId) {
    const auto it = controlBlockNames().find(typeId);
    return it == controlBlockNames().end() ? std::string(typeId) : std::string(it->second.first);
}

std::string controlBlockTranslationsJson(std::string_view typeId) {
    const auto it = controlBlockNames().find(typeId);
    const std::string english = it == controlBlockNames().end() ? std::string(typeId) : std::string(it->second.second);
    return nlohmann::json{{"en", {{"name", english}}}}.dump();
}

void registerBuiltinComponents(ComponentRegistry& reg, registry::ComponentMetadataRegistry& metadata,
                                simulation::Scheduler& scheduler,
                                std::shared_ptr<protocols::VirtualIndustrialBus> protocolBus) {
    mcu::lqemu::registerCheckedMcuFactory(reg,scheduler);
    const auto registerBuiltinMetadata =
        [&metadata](std::string typeId,
                    std::string displayName,
                    std::vector<PropertySchema> propertySchema,
                    std::string translationsJson,
                    std::optional<ReadoutFormat> readoutFormat = std::nullopt,
                    std::optional<InteractionKind> interactionKind = std::nullopt,
                    std::vector<std::string> canonicalPinIds = {}) {
            registry::ComponentMetadata meta;
            meta.typeId = std::move(typeId);
            meta.displayName = std::move(displayName);
            meta.propertySchema = std::move(propertySchema);
            meta.language = "pt-BR";
            meta.translationsJson = std::move(translationsJson);
            meta.readoutFormat = std::move(readoutFormat);
            meta.interactionKind = std::move(interactionKind);
            // Mesmos ids canônicos que a factory acima usa como fallback quando o chamador não
            // manda pino explícito (`pos[N].id.empty() ? "..." : pos[N].id`) -- ABI v2 expõe isso
            // pra `getPropertySchemas` (`pinIdsByTypeId`) em vez da Extension manter uma 2ª cópia
            // hardcoded do mesmo dado (ver .spec/archive/legacy-v2/lasecsimul-native-devices.spec).
            for (const std::string& pinId : canonicalPinIds) meta.pins.push_back(Pin{pinId, 0.0, 0.0});
            metadata.registerMetadata(std::move(meta));
        };
    reg.registerFactory("passive.resistor", [](const ComponentParams& p) {
        const auto pos = p.pins<2>();
        // `propertyOrDefault` (não `p.property()`) -- valida contra o schema antes de aceitar (achado
        // de auditoria arquitetural 2026-07-09, D4): um valor salvo fora de faixa/tipo errado cai no
        // default com log em vez de ser aplicado sem checagem nenhuma.
        const double resistance = std::get<double>(propertyOrDefault(p.properties, components::Resistor::propertySchema().front()));
        return std::make_unique<components::Resistor>(
            std::array<Pin, 2>{Pin{pos[0].id.empty() ? "p1" : pos[0].id, pos[0].x, pos[0].y},
                                Pin{pos[1].id.empty() ? "p2" : pos[1].id, pos[1].x, pos[1].y}},
            resistance);
    });
    registerBuiltinMetadata(
        "passive.resistor",
        "Resistor",
        components::Resistor::propertySchema(),
        R"json({"en":{"name":"Resistor","properties":{"resistance":{"label":"Resistance","group":"Electrical"}}}})json",
        std::nullopt, std::nullopt, std::vector<std::string>{"p1", "p2"});

    reg.registerFactory("passive.capacitor", [](const ComponentParams& p) {
        const auto pos = p.pins<2>();
        const double capacitance = std::get<double>(propertyOrDefault(p.properties, components::Capacitor::propertySchema().front()));
        return std::make_unique<components::Capacitor>(
            std::array<Pin, 2>{Pin{pos[0].id.empty() ? "p1" : pos[0].id, pos[0].x, pos[0].y},
                                Pin{pos[1].id.empty() ? "p2" : pos[1].id, pos[1].x, pos[1].y}},
            capacitance);
    });
    registerBuiltinMetadata(
        "passive.capacitor",
        "Capacitor",
        components::Capacitor::propertySchema(),
        R"json({"en":{"name":"Capacitor","properties":{"capacitance":{"label":"Capacitance","group":"Electrical"}}}})json");

    reg.registerFactory("passive.inductor", [](const ComponentParams& p) {
        const auto pos = p.pins<2>();
        const double inductance = std::get<double>(propertyOrDefault(p.properties, components::Inductor::propertySchema().front()));
        return std::make_unique<components::Inductor>(
            std::array<Pin, 2>{Pin{pos[0].id.empty() ? "p1" : pos[0].id, pos[0].x, pos[0].y},
                                Pin{pos[1].id.empty() ? "p2" : pos[1].id, pos[1].x, pos[1].y}},
            inductance);
    });
    registerBuiltinMetadata(
        "passive.inductor",
        "Indutor",
        components::Inductor::propertySchema(),
        R"json({"en":{"name":"Inductor","properties":{"inductance":{"label":"Inductance","group":"Electrical"}}}})json");

    reg.registerFactory("connectors.tunnel", [](const ComponentParams& p) {
        const auto pos = p.pins<1>();
        return std::make_unique<components::Tunnel>(Pin{pos[0].id.empty() ? "pin" : pos[0].id, pos[0].x, pos[0].y});
    });
    registerBuiltinMetadata(
        "connectors.tunnel",
        "Túnel",
        std::vector<PropertySchema>{},
        R"json({"en":{"name":"Tunnel"}})json",
        std::nullopt, std::nullopt, std::vector<std::string>{"pin"});

    // O equivalente de connectors.tunnel para o domínio Signal Graph -- marca um pino de fronteira
    // de `.lssubcircuit` (`SubcircuitInterfaceDef::domain == "signal"`) sem NENHUM pino elétrico
    // (ver SignalTunnel.hpp): `pinIds` vazio aqui é deliberado, nunca `{"pin"}` como o elétrico --
    // um `SignalTunnel` nunca aparece no Netlist, só em `signalPorts()`.
    reg.registerFactory("connectors.signal_tunnel", [](const ComponentParams& p) {
        return std::make_unique<components::SignalTunnel>(p);
    });
    registerBuiltinMetadata(
        "connectors.signal_tunnel",
        "Túnel de Sinal",
        std::vector<PropertySchema>{},
        R"json({"en":{"name":"Signal Tunnel"}})json",
        std::nullopt, std::nullopt, std::vector<std::string>{});

    // Componentes Signal Engine que ainda fazem parte do runtime: Constante, a ferramenta dedicada
    // de sintonia PID e o acumulador de processo. Os antigos blocos de controle são convertidos pela
    // migração de projeto para a biblioteca `sl.*` antes de chegarem ao Core; não registre factories
    // para typeIds legados. `pinIds` vazio como `connectors.signal_tunnel`: não entram no Netlist.
    for (const std::string_view mathTypeId : components::SignalMathBlock::signalMathTypeIds()) {
        if (mathTypeId != "control.constant" && mathTypeId != "control.pid_station" &&
            mathTypeId != components::SignalMathBlock::kProcessAccumulatorTypeId) continue;
        const std::string typeId(mathTypeId);
        reg.registerFactory(typeId, [typeId](const ComponentParams& p) {
            return std::make_unique<components::SignalMathBlock>(typeId, p);
        });
        // `readoutFormat` escalar: a saída do bloco vira leitura de telemetria normal (o mesmo
        // caminho do voltímetro/sonda), que é o que permite à camada gráfica de supervisório
        // (`graphics.*`) mostrar nível/PV/saída de PID sem nenhum canal novo de IPC. Ver
        // `SignalMathBlock::readoutFormat` e `SimulationSession::sampleSignalMathOutputsUnlocked`.
        registerBuiltinMetadata(typeId, controlBlockDisplayName(mathTypeId), std::vector<PropertySchema>{},
                                controlBlockTranslationsJson(mathTypeId),
                                components::SignalMathBlock::readoutFormat(), std::nullopt,
                                std::vector<std::string>{});
    }

    // Biblioteca de blocos equivalente ao Simulink (`sl.*`, docs/66): uma factory por bloco da
    // especificação embutida (`project/schema/block-library/*.json`). O schema de propriedades vem da
    // mesma especificação (nomes programáticos oficiais, rótulos pt-BR, tradução en).
    for (const components::blocks::BlockSpec& spec : components::blocks::blockLibrary()) {
        reg.registerFactory(spec.typeId, [&spec](const ComponentParams& p) {
            return std::make_unique<components::blocks::LibraryBlock>(spec, p);
        });
        nlohmann::json properties = nlohmann::json::object();
        for (const components::blocks::ParamSpec& param : spec.params)
            properties[param.name] = {{"label", param.titleEn}, {"group", param.group.empty() ? "Parameters" : param.group}};
        const nlohmann::json translations{{"en", {{"name", spec.name}, {"properties", properties}}}};
        registerBuiltinMetadata(spec.typeId, spec.titlePt, components::blocks::LibraryBlock::propertySchema(spec),
                                translations.dump(), components::blocks::LibraryBlock::readoutFormat(), std::nullopt,
                                std::vector<std::string>{});
    }

    reg.registerFactory(components::SignalConstant::kTypeId, [](const ComponentParams& p) {
        return std::make_unique<components::SignalConstant>(p);
    });
    registerBuiltinMetadata(components::SignalConstant::kTypeId, "Constante", components::SignalConstant::propertySchema(),
                            R"json({"en":{"name":"Constant"}})json", components::SignalConstant::readoutFormat(), std::nullopt,
                            std::vector<std::string>{});

    reg.registerFactory(python::PythonProgramBlock::kTypeId, [](const ComponentParams& p) {
        return std::make_unique<python::PythonProgramBlock>(p);
    });
    registerBuiltinMetadata(python::PythonProgramBlock::kTypeId, "Python Programável",
                            python::PythonProgramBlock::propertySchema(),
                            R"json({"en":{"name":"Programmable Python"}})json",
                            std::nullopt, std::nullopt, std::vector<std::string>{});

    reg.registerFactory("graphics.slider", [](const ComponentParams& p) {
        return std::make_unique<components::ManualSignalSlider>(p);
    });
    registerBuiltinMetadata("graphics.slider", "Slider HMI", components::ManualSignalSlider::propertySchema(),
                            R"json({"en":{"name":"HMI Slider"}})json", std::nullopt, std::nullopt,
                            std::vector<std::string>{});

    reg.registerFactory("bridges.voltage_sensor", [](const ComponentParams& p) {
        return std::make_unique<components::SignalVoltageSensor>(makeNamedPins2(p, "p", "n"));
    });
    registerBuiltinMetadata("bridges.voltage_sensor", "Sensor de Tensao", {},
                            R"json({"en":{"name":"Voltage Sensor"}})json", std::nullopt, std::nullopt, {"p", "n"});
    reg.registerFactory("bridges.current_sensor", [](const ComponentParams& p) {
        return std::make_unique<components::SignalCurrentSensor>(makeNamedPins2(p, "p", "n"));
    });
    registerBuiltinMetadata("bridges.current_sensor", "Sensor de Corrente", {},
                            R"json({"en":{"name":"Current Sensor"}})json", std::nullopt, std::nullopt, {"p", "n"});
    reg.registerFactory("bridges.digital_input", [](const ComponentParams& p) {
        return std::make_unique<components::SignalDigitalInput>(makeNamedPins2(p, "p", "n"));
    });
    registerBuiltinMetadata("bridges.digital_input", "Entrada Digital", {},
                            R"json({"en":{"name":"Digital Input"}})json", std::nullopt, std::nullopt, {"p", "n"});
    reg.registerFactory("bridges.controlled_voltage_source", [](const ComponentParams& p) {
        return std::make_unique<components::SignalControlledVoltageSource>(makeNamedPins2(p, "p", "n"));
    });
    registerBuiltinMetadata("bridges.controlled_voltage_source", "Fonte de Tensao por Sinal", {},
                            R"json({"en":{"name":"Signal Controlled Voltage Source"}})json", std::nullopt, std::nullopt, {"p", "n"});
    reg.registerFactory("bridges.controlled_current_source", [](const ComponentParams& p) {
        return std::make_unique<components::SignalControlledCurrentSource>(makeNamedPins2(p, "p", "n"));
    });
    registerBuiltinMetadata("bridges.controlled_current_source", "Fonte de Corrente por Sinal", {},
                            R"json({"en":{"name":"Signal Controlled Current Source"}})json", std::nullopt, std::nullopt, {"p", "n"});
    reg.registerFactory("bridges.controlled_resistor", [](const ComponentParams& p) {
        return std::make_unique<components::SignalControlledResistor>(makeNamedPins2(p, "p", "n"), p.property("resistance", 100.0));
    });
    registerBuiltinMetadata("bridges.controlled_resistor", "Resistor por Sinal", {},
                            R"json({"en":{"name":"Signal Controlled Resistor"}})json", std::nullopt, std::nullopt, {"p", "n"});
    reg.registerFactory("bridges.digital_output", [](const ComponentParams& p) {
        return std::make_unique<components::SignalDigitalOutput>(makeNamedPins2(p, "p", "n"));
    });
    registerBuiltinMetadata("bridges.digital_output", "Saida Digital", {},
                            R"json({"en":{"name":"Digital Output"}})json", std::nullopt, std::nullopt, {"p", "n"});
    reg.registerFactory("logic.adc", [](const ComponentParams& p) {
        const auto schema = components::AdcConverter::propertySchema().front();
        return std::make_unique<components::AdcConverter>(
            makePins9(p, {"in", "d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7"}),
            std::get<double>(propertyOrDefault(p.properties, schema)));
    });
    registerBuiltinMetadata("logic.adc", "Conversor A/D", components::AdcConverter::propertySchema(),
                            R"json({"en":{"name":"ADC","properties":{"vref":{"label":"Reference Voltage","group":"Conversion"}}}})json",
                            std::nullopt, std::nullopt, {"in", "d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7"});
    reg.registerFactory("logic.dac", [](const ComponentParams& p) {
        const auto schema = components::DacConverter::propertySchema().front();
        return std::make_unique<components::DacConverter>(
            makePins9(p, {"d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7", "out"}),
            std::get<double>(propertyOrDefault(p.properties, schema)));
    });
    registerBuiltinMetadata("logic.dac", "Conversor D/A", components::DacConverter::propertySchema(),
                            R"json({"en":{"name":"DAC","properties":{"vref":{"label":"Reference Voltage","group":"Conversion"}}}})json",
                            std::nullopt, std::nullopt, {"d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7", "out"});

    reg.registerFactory("connectors.bus", [](const ComponentParams& p) {
        const auto schemas = components::Bus::propertySchema();
        const size_t width = static_cast<size_t>(std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "width"))));
        const size_t startBit = static_cast<size_t>(std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "startBit"))));
        return std::make_unique<components::Bus>(width, startBit);
    });
    registerBuiltinMetadata(
        "connectors.bus",
        "Barramento",
        components::Bus::propertySchema(),
        R"json({"en":{"name":"Bus","properties":{"width":{"label":"Width","group":"Bus"},"startBit":{"label":"Start bit","group":"Bus"}}}})json");

    reg.registerFactory("connectors.socket", [](const ComponentParams& p) {
        return std::make_unique<components::SimulidePassiveState>("connectors.socket", makePinVector(p, 8),
                                                                  std::vector<PropertySchema>{});
    });
    registerBuiltinMetadata(
        "connectors.socket",
        "Soquete",
        std::vector<PropertySchema>{},
        R"json({"en":{"name":"Socket"}})json");

    reg.registerFactory("connectors.header", [](const ComponentParams& p) {
        return std::make_unique<components::SimulidePassiveState>("connectors.header", makePinVector(p, 8),
                                                                  std::vector<PropertySchema>{});
    });
    registerBuiltinMetadata(
        "connectors.header",
        "Cabecalho",
        std::vector<PropertySchema>{},
        R"json({"en":{"name":"Header"}})json");

    reg.registerFactory("other.ground", [](const ComponentParams& p) {
        const auto pos = p.pins<1>();
        return std::make_unique<components::Ground>(Pin{pos[0].id.empty() ? "pin" : pos[0].id, pos[0].x, pos[0].y});
    });
    registerBuiltinMetadata(
        "other.ground",
        "Terra (0 V)",
        std::vector<PropertySchema>{},
        R"json({"en":{"name":"Ground (0 V)"}})json",
        std::nullopt, std::nullopt, std::vector<std::string>{"pin"});

    reg.registerFactory("sources.dc_voltage", [](const ComponentParams& p) {
        const auto pos = p.pins<2>();
        const double voltage = std::get<double>(propertyOrDefault(p.properties, components::DcVoltageSource::propertySchema().front()));
        return std::make_unique<components::DcVoltageSource>(
            std::array<Pin, 2>{Pin{pos[0].id.empty() ? "p1" : pos[0].id, pos[0].x, pos[0].y},
                                Pin{pos[1].id.empty() ? "p2" : pos[1].id, pos[1].x, pos[1].y}},
            voltage);
    });
    registerBuiltinMetadata(
        "sources.dc_voltage",
        "Fonte de Tensão",
        components::DcVoltageSource::propertySchema(),
        R"json({"en":{"name":"DC Voltage Source","properties":{"voltage":{"label":"Voltage","group":"Electrical"}}}})json");

    reg.registerFactory("active.diode", [](const ComponentParams& p) {
        const auto pos = p.pins<2>();
        const double saturationCurrent = std::get<double>(propertyOrDefault(p.properties, components::Diode::propertySchema().front()));
        return std::make_unique<components::Diode>(
            std::array<Pin, 2>{Pin{pos[0].id.empty() ? "anode" : pos[0].id, pos[0].x, pos[0].y},
                                Pin{pos[1].id.empty() ? "cathode" : pos[1].id, pos[1].x, pos[1].y}},
            saturationCurrent);
    });
    registerBuiltinMetadata(
        "active.diode",
        "Diodo",
        components::Diode::propertySchema(),
        R"json({"en":{"name":"Diode","properties":{"saturationCurrent":{"label":"Saturation Current","group":"Electrical"}}}})json");

    reg.registerFactory("logic.button", [](const ComponentParams& p) {
        const auto pos = p.pins<2>();
        const bool pressed = std::get<bool>(propertyOrDefault(p.properties, components::Button::propertySchema().front()));
        return std::make_unique<components::Button>(
            std::array<Pin, 2>{Pin{pos[0].id.empty() ? "p1" : pos[0].id, pos[0].x, pos[0].y},
                                Pin{pos[1].id.empty() ? "p2" : pos[1].id, pos[1].x, pos[1].y}},
            pressed);
    });
    registerBuiltinMetadata(
        "logic.button",
        "Botão",
        components::Button::propertySchema(),
        R"json({"en":{"name":"Push Button","properties":{"pressed":{"label":"Pressed","group":"Electrical"}}}})json");

    const auto englishName = [](const std::string& label) { return R"json({"en":{"name":")json" + label + R"json("}})json"; };

    const auto registerResistorLike = [&](const std::string& typeId, const std::string& label, double defaultOhm) {
        std::vector<PropertySchema> schema{
            components::detail::numberSchema("resistance", "Resistencia", "ohm", defaultOhm, 1e-9, 1.0,
                                             PropertySchemaShowOnSymbol)};
        reg.registerFactory(typeId, [&, typeId, schema](const ComponentParams& p) {
            const double resistance = std::get<double>(propertyOrDefault(p.properties, schema.front()));
            return std::make_unique<components::SimulideTwoPinResistor>(typeId, makePins2(p), resistance, schema);
        });
        registerBuiltinMetadata(typeId, label, schema, englishName(label));
    };
    registerResistorLike("passive.variable_resistor", "Variable Resistor", 10000.0);
    // `passive.ldr`/`thermistor`/`rtd`/`force_strain_gauge` REMOVIDOS (achado de auditoria
    // 2026-07-08): eram resistores estáticos disfarçados (`SimulideTwoPinResistor`, sem NENHUMA
    // resposta a luz/temperatura/força -- eletricamente indistinguível de um `passive.resistor`
    // comum), catalogados em "Passivos > Resistive Sensors", DUPLICANDO os sensores REAIS
    // (`sensors.ldr`/`thermistor`/`rtd`/`strain`, física de verdade em `devices/simulide-sensors/
    // src/lib.c`, catalogados em "Sensores") sob um nome/pasta diferente -- um usuário pegando "LDR"
    // pela pasta óbvia ("Passivos") ganhava o componente ERRADO, sem aviso nenhum. Fonte única de
    // verdade agora: só `sensors.*` (ver `component-catalog.json`, entradas correspondentes também
    // removidas).

    // DIP de 8 resistores independentes (`ResistorArray`, não `SimulideTwoPinResistor`) -- achado de
    // auditoria 2026-07-08: só os 2 primeiros dos 16 pinos declarados no `package` eram
    // eletricamente reais, os outros 14 ficavam flutuando (topologia errada, não só simplificação).
    // Resistência ÚNICA compartilhada por todos os 8 pares, igual ao `resistordip.cpp` real
    // (`for (eResistor* res : m_resistor) res->setResistance(m_resistance)`, default 100Ω real).
    // Redimensionamento dinâmico e modo "Pullup" (barramento) do original NÃO implementados aqui --
    // fora de escopo desta correção, catálogo atual declara os 16 pinos como fixos.
    reg.registerFactory("passive.resistor_dip", [](const ComponentParams& p) {
        const double resistance = std::get<double>(propertyOrDefault(p.properties, components::ResistorArray::propertySchema(100.0).front()));
        return std::make_unique<components::ResistorArray>("passive.resistor_dip", makePinVector(p, 16), resistance);
    });
    registerBuiltinMetadata("passive.resistor_dip", "ResistorDip", components::ResistorArray::propertySchema(100.0),
                            englishName("ResistorDip"));

    reg.registerFactory("passive.potentiometer", [&](const ComponentParams& p) {
        const std::vector<PropertySchema> schemas = components::SimulidePotentiometer::propertySchema();
        const double resistance = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "resistance")));
        const double position = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "position")));
        return std::make_unique<components::SimulidePotentiometer>("passive.potentiometer", makePins3(p), resistance, position);
    });
    registerBuiltinMetadata("passive.potentiometer", "Potentiometer", components::SimulidePotentiometer::propertySchema(),
                            englishName("Potentiometer"));

    reg.registerFactory("passive.electrolytic_capacitor", [&](const ComponentParams& p) {
        const double capacitance = std::get<double>(propertyOrDefault(p.properties, components::Capacitor::propertySchema().front()));
        return std::make_unique<components::Capacitor>(makePins2(p), capacitance);
    });
    registerBuiltinMetadata("passive.electrolytic_capacitor", "Electrolytic Capacitor",
                            components::Capacitor::propertySchema(), englishName("Electrolytic Capacitor"));
    reg.registerFactory("passive.variable_capacitor", [&](const ComponentParams& p) {
        const double capacitance = std::get<double>(propertyOrDefault(p.properties, components::Capacitor::propertySchema().front()));
        return std::make_unique<components::Capacitor>(makePins2(p), capacitance);
    });
    registerBuiltinMetadata("passive.variable_capacitor", "Variable Capacitor", components::Capacitor::propertySchema(),
                            englishName("Variable Capacitor"));
    reg.registerFactory("passive.variable_inductor", [&](const ComponentParams& p) {
        const double inductance = std::get<double>(propertyOrDefault(p.properties, components::Inductor::propertySchema().front()));
        return std::make_unique<components::Inductor>(makePins2(p), inductance);
    });
    registerBuiltinMetadata("passive.variable_inductor", "Variable Inductor", components::Inductor::propertySchema(),
                            englishName("Variable Inductor"));

    std::vector<PropertySchema> transformerSchema{
        components::detail::numberSchema("coupling", "Coeficiente de Acoplamento", "", 0.99, 0.0, 0.01),
        components::detail::numberSchema("baseInductance", "Indutancia Base", "H", 1.0, 1e-9, 0.1)};
    transformerSchema[0].maxValue = 1.0;
    reg.registerFactory("passive.transformer", [&, transformerSchema](const ComponentParams& p) {
        return std::make_unique<components::SimulidePassiveState>("passive.transformer", makePinVector(p, 4), transformerSchema);
    });
    registerBuiltinMetadata("passive.transformer", "Transformer", transformerSchema, englishName("Transformer"));

    const auto registerSwitchLike = [&](const std::string& typeId, const std::string& label, size_t pinCount) {
        reg.registerFactory(typeId, [&, typeId, pinCount](const ComponentParams& p) {
            // Schema COMPLETO (5 campos) usado como contrato de construção pra QUALQUER typeId --
            // `propertySchemaFor(typeId)` (usado só pra metadata/UI) devolve um subconjunto pra
            // switch/switch_dip (só closed/normallyClosed); `SimulideSwitch::SimulideSwitch()` sempre
            // aceita os 5 parâmetros, então validar contra o subconjunto quebraria
            // (`schemaById` cairia no fallback string-typed pra doubleThrow/poles/key nesse caso).
            const std::vector<PropertySchema> schemas = components::SimulideSwitch::pushPropertySchema();
            std::string key;
            if (const auto it = p.properties.find("key"); it != p.properties.end()) {
                if (const std::string* value = std::get_if<std::string>(&it->second)) key = *value;
            }
            // Push e' momentaneo: um fechamento salvo enquanto o ponteiro estava pressionado (ou
            // antes de VS Code/host encerrar) nao pode reaparecer no proximo load segurando EN/BOOT
            // em GND para sempre. O runtime ainda altera `closed` normalmente via setProperty.
            const bool closed = typeId == "switches.push"
                ? false
                : std::get<bool>(propertyOrDefault(p.properties, schemaById(schemas, "closed")));
            const bool normallyClosed = std::get<bool>(propertyOrDefault(p.properties, schemaById(schemas, "normallyClosed")));
            const bool doubleThrow = std::get<bool>(propertyOrDefault(p.properties, schemaById(schemas, "doubleThrow")));
            const double poles = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "poles")));
            return std::make_unique<components::SimulideSwitch>(
                typeId, makePinVector(p, pinCount), closed, normallyClosed, doubleThrow, poles, std::move(key));
        });
        registerBuiltinMetadata(typeId, label, components::SimulideSwitch::propertySchemaFor(typeId),
                                englishName(label), std::nullopt,
                                components::SimulideSwitch::interactionKindFor(typeId));
    };
    registerSwitchLike("switches.push", "Push", 2);
    registerSwitchLike("switches.switch", "Switch (all)", 2);
    registerSwitchLike("switches.switch_dip", "Switch Dip", 16);

    reg.registerFactory("switches.relay", [&](const ComponentParams& p) {
        const std::vector<PropertySchema> schemas = components::SimulideRelay::propertySchema();
        const double iOn = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "iOn")));
        const double iOff = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "iOff")));
        const bool normallyClosed = std::get<bool>(propertyOrDefault(p.properties, schemaById(schemas, "normallyClosed")));
        return std::make_unique<components::SimulideRelay>(makePinVector(p, 4), iOn, iOff, normallyClosed);
    });
    registerBuiltinMetadata("switches.relay", "Relay (all)", components::SimulideRelay::propertySchema(),
                            englishName("Relay (all)"));

    // Limite de 8 rows/8 columns (16 pinos no máximo) -- mesma ordem de grandeza do maior builtin de
    // pino fixo já existente (`switches.switch_dip`, 16 pinos). Sem isto `rows`/`columns` seriam
    // ilimitados (`numberSchema` só tinha `minValue` até esta mudança) e o pino sintético que
    // `makePinVector` cria pra preencher o que faltar (`Pin{}`, sem id/posição reais) apareceria como
    // pino "fantasma" sem conexão elétrica real -- TR-9.
    std::vector<PropertySchema> keypadSchema{
        components::detail::boolSchema("diodes", "Diodos", false),
        components::detail::boolSchema("diodesDirection", "Direcao dos Diodos", false),
        components::detail::numberSchema("rows", "Linhas", "", 4.0, 1.0, 1.0,
                                         PropertySchemaAffectsTopology | PropertySchemaAffectsPinCount, 8.0),
        components::detail::numberSchema("columns", "Colunas", "", 4.0, 1.0, 1.0,
                                         PropertySchemaAffectsTopology | PropertySchemaAffectsPinCount, 8.0),
        components::detail::textSchema("keyLabels", "Rotulos", "123A456B789C*0#D"),
        // Estado de tecla pressionada (bitmask, bit `row*columns+col`) -- substitui o clique
        // interativo do mouse por tecla que o SimulIDE real tem (fora de escopo aqui, exigiria UI +
        // IPC novos); a matriz elétrica em si (`components::Keypad`) é real, só a FONTE do estado é
        // uma propriedade em vez de um clique -- ver achado de auditoria 2026-07-08.
        components::detail::numberSchema("pressedMask", "Teclas Pressionadas (bitmask)", "", 0.0, 0.0, 1.0)};
    // keypad.cpp real: addPropGroup({tr("Main"), {diodes, direction, rows, cols, keyLabels}, 0}) --
    // as 5 propriedades ficam no MESMO grupo/aba. numberSchema/boolSchema/textSchema tem grupo
    // default diferente cada (Eletrica/Eletrica/Geral) porque isso é o correto pra maioria dos
    // devices -- aqui precisa sobrescrever igual `pushPropertySchema()` faz, senão "Rotulos das
    // teclas" cai numa aba/seção separada de "Linhas"/"Colunas" na Webview (bug relatado: usuário
    // via os campos numéricos mas achava que faltava o campo de rótulos).
    for (PropertySchema& schema : keypadSchema) schema.group = "Principal";
    // Pinos = rows+columns, igual ao `keypad.cpp` real do SimulIDE (`m_pin[m_rows+col]`, matriz de
    // varredura -- nunca rows*columns). Dado declarado (`ComponentPinSpec`), não fórmula escrita à
    // mão -- `SimulidePassiveState` resolve isto na criação E a cada edição de `rows`/`columns`
    // (`PropertySchemaAffectsPinCount`), via `resolveDynamicPins` (único intérprete do projeto).
    const ComponentPinSpec keypadPinSpec{{}, {{"pin-", "rows"}, {"pin-", "columns"}}};
    // `stamp()` real (matriz linha/coluna real, ver `components::Keypad`) -- antes usava
    // `SimulidePassiveState` (no-op puro), apertar tecla nunca fazia nada eletricamente (achado de
    // auditoria 2026-07-08).
    reg.registerFactory("switches.keypad", [keypadPinSpec, keypadSchema](const ComponentParams& p) {
        const size_t rows = static_cast<size_t>(
            std::max(1.0, std::get<double>(propertyOrDefault(p.properties, schemaById(keypadSchema, "rows")))));
        const size_t columns = static_cast<size_t>(
            std::max(1.0, std::get<double>(propertyOrDefault(p.properties, schemaById(keypadSchema, "columns")))));
        const bool diodes = std::get<bool>(propertyOrDefault(p.properties, schemaById(keypadSchema, "diodes")));
        const bool diodesDirection =
            std::get<bool>(propertyOrDefault(p.properties, schemaById(keypadSchema, "diodesDirection")));
        const double pressedMask =
            std::get<double>(propertyOrDefault(p.properties, schemaById(keypadSchema, "pressedMask")));
        std::vector<Pin> pins = resolveDynamicPins(keypadPinSpec, p.properties);
        return std::make_unique<components::Keypad>(std::move(pins), rows, columns, diodes, diodesDirection, pressedMask);
    });
    registerBuiltinMetadata("switches.keypad", "KeyPad", keypadSchema, englishName("KeyPad"));

    const auto registerDiodeLike = [&](const std::string& typeId, const std::string& label, double threshold) {
        reg.registerFactory(typeId, [&, typeId, threshold](const ComponentParams& p) {
            const std::vector<PropertySchema> schemas = components::SimulideDiodeLike::propertySchema(threshold, 1.0);
            const double thresholdValue = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "threshold")));
            const double resistance = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "resistance")));
            return std::make_unique<components::SimulideDiodeLike>(typeId, makePins2(p), thresholdValue, resistance);
        });
        registerBuiltinMetadata(typeId, label, components::SimulideDiodeLike::propertySchema(threshold, 1.0),
                                englishName(label));
    };
    // "active.diac"/"active.scr"/"active.triac" (e mais abaixo "active.bjt"/"mosfet"/"jfet"):
    // registro built-in aqui é CONFIRMADAMENTE código morto em produção -- `devices/simulide-complex`
    // (KIND_DIAC/SCR/TRIAC/BJT/MOSFET/JFET em `lib.c`) registra os MESMOS typeIds via
    // `SimulationSession::registerKnownPluginTypes()`, chamado DEPOIS de `registerBuiltinComponents`
    // (ver App::activate() abaixo) usando `ComponentRegistry::replaceFactory` -- o plugin sempre
    // vence quando carregado. Mantido como fallback (nunca exercitado se o plugin carrega) --
    // não vale a pena portar Shockley/ruptura pra estes (built-in E plugin usam o mesmo modelo
    // simplificado on/off hoje; consertar de verdade exigiria mexer no `lib.c` do plugin, que é
    // quem manda). Ver .spec/archive/legacy-v2/lasecsimul.spec seção 7.4 e memória do projeto.
    registerDiodeLike("active.diac", "Diac", 30.0);
    registerDiodeLike("active.scr", "SCR", 0.8);
    registerDiodeLike("active.triac", "Triac", 0.8);

    // Zener: reaproveita a MESMA classe `Diode` (Shockley + Newton amortecido REAL,
    // `hasConverged()` genuíno) de `active.diode` -- não a `SimulideDiodeLike` simplificada de
    // cima, que sequer modelava ruptura reversa (só um limiar direto de 5.1V, fisicamente errado
    // pra um zener: o comportamento útil de um zener é a ruptura REVERSA, não um joelho direto
    // alto). `supportsBreakdown=true` expõe a propriedade `breakdownVoltage` editável (default
    // 5.1V, igual ao valor antigo -- só a FÍSICA por trás mudou).
    reg.registerFactory("active.zener", [](const ComponentParams& p) {
        const auto pos = p.pins<2>();
        const std::vector<PropertySchema> schemas = components::Diode::propertySchema(true);
        const double saturationCurrent = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "saturationCurrent")));
        const double breakdownVoltage = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "breakdownVoltage")));
        return std::make_unique<components::Diode>(
            std::array<Pin, 2>{Pin{pos[0].id.empty() ? "anode" : pos[0].id, pos[0].x, pos[0].y},
                                Pin{pos[1].id.empty() ? "cathode" : pos[1].id, pos[1].x, pos[1].y}},
            saturationCurrent, 0.02585, breakdownVoltage, true);
    });
    registerBuiltinMetadata("active.zener", "Zener Diode", components::Diode::propertySchema(true),
                            englishName("Zener Diode"));

    const auto registerTransistorLike = [&](const std::string& typeId, const std::string& label, bool pnp) {
        reg.registerFactory(typeId, [&, typeId, pnp](const ComponentParams& p) {
            const double beta = std::get<double>(propertyOrDefault(p.properties, components::SimulideTransistorLike::propertySchema().front()));
            return std::make_unique<components::SimulideTransistorLike>(typeId, makePins3(p), beta, pnp);
        });
        registerBuiltinMetadata(typeId, label, components::SimulideTransistorLike::propertySchema(), englishName(label));
    };
    registerTransistorLike("active.bjt", "BJT", false);
    registerTransistorLike("active.mosfet", "Mosfet", false);
    registerTransistorLike("active.jfet", "Jfet", false);

    // OpAmp/Comparator: `stamp()` real (fonte controlada linearizada por round, ver
    // `components::OpAmp`) -- antes usavam `SimulidePassiveState`, cujo `stamp()` é um no-op puro
    // (`SimulideBuiltins.hpp`), ou seja, os dois ficavam eletricamente inertes (achado de auditoria
    // 2026-07-08). O amp-op segue o SimulIDE: satura nos pinos de alimentação (`powerPins`, que só
    // existem quando ligados -- pinos dinâmicos) ou em `voltPos`/`voltNeg` (ver OpAmp.hpp).
    const std::vector<PropertySchema> opAmpSchema = components::OpAmp::propertySchema();
    reg.registerFactory("active.opamp", [](const ComponentParams& p) {
        return std::make_unique<components::OpAmp>(components::OpAmp::configFrom(p.properties));
    });
    registerBuiltinMetadata("active.opamp", "OpAmp", opAmpSchema, englishName("OpAmp"));
    const auto comparatorSchema = components::Comparator::propertySchema();
    reg.registerFactory("active.comparator", [comparatorSchema](const ComponentParams& p) {
        const auto pos = makePinVector(p, 3);
        const double high = std::get<double>(propertyOrDefault(p.properties, schemaById(comparatorSchema, "outputHighVoltage")));
        const bool inverted = std::get<bool>(propertyOrDefault(p.properties, schemaById(comparatorSchema, "inverted")));
        return std::make_unique<components::Comparator>(std::array<Pin, 3>{pos[0], pos[1], pos[2]}, high, inverted);
    });
    registerBuiltinMetadata("active.comparator", "Comparator", comparatorSchema, englishName("Comparator"));

    // `mux_analog.cpp` real do SimulIDE: pinos = Z (saída) + enable + `addrBits` (linhas de
    // endereço) + `2^addrBits` (canais) -- default `addrBits=3` -> 8 canais (`setAddrBits(3)`).
    // Aqui "channels" é o Nº DE CANAIS diretamente (mais intuitivo que expor `addrBits` bruto na
    // UI) -- `addrBits` é DERIVADO via `Log2Ceil`, nunca um segundo campo editável. Default
    // corrigido pra 8.0 (igual ao SimulIDE real) -- o valor antigo (3.0) media "canais" contra um
    // pino fixo de 5, sem relação real com `addrBits`; 64 de teto é folga generosa (7 bits de
    // endereço, 73 pinos), não um limite físico conhecido do componente.
    // `stamp()` real (chaveamento resistivo real, ver `components::AnalogMux`) -- antes usava
    // `SimulidePassiveState` (no-op puro), ficando eletricamente inerte (achado de auditoria
    // 2026-07-08). Pinos dinâmicos continuam via `ComponentPinSpec`/`resolveDynamicPins`, agora
    // interpretados também pela classe elétrica (`AnalogMux::pinSpec()`), não só pra contagem.
    std::vector<PropertySchema> muxAnalogSchema{components::AnalogMux::schema()};
    reg.registerFactory("active.analog_mux", [muxAnalogSchema](const ComponentParams& p) {
        const double channels = std::get<double>(propertyOrDefault(p.properties, muxAnalogSchema.front()));
        std::vector<Pin> pins = resolveDynamicPins(components::AnalogMux::pinSpec(), p.properties);
        return std::make_unique<components::AnalogMux>(std::move(pins), channels);
    });
    registerBuiltinMetadata("active.analog_mux", "Analog Mux", muxAnalogSchema, englishName("Analog Mux"));

    reg.registerFactory("active.volt_regulator", [&](const ComponentParams& p) {
        const double voltage =
            std::get<double>(propertyOrDefault(p.properties, components::SimulideVoltageRegulator::propertySchema().front()));
        return std::make_unique<components::SimulideVoltageRegulator>(makePins3(p), voltage);
    });
    registerBuiltinMetadata("active.volt_regulator", "Volt. Regulator",
                            components::SimulideVoltageRegulator::propertySchema(), englishName("Volt. Regulator"));

    const auto registerOutputState = [&](const std::string& typeId, const std::string& label, size_t pinCount,
                                         std::vector<PropertySchema> schema,
                                         std::optional<ComponentPinSpec> pinSpec = std::nullopt) {
        reg.registerFactory(typeId, [&, typeId, pinCount, schema, pinSpec](const ComponentParams& p) {
            return std::make_unique<components::SimulidePassiveState>(typeId, makePinVector(p, pinCount), schema,
                                                                       p.properties, pinSpec);
        });
        registerBuiltinMetadata(typeId, label, schema, englishName(label));
    };
    // Família LED inteira (led/led_rgb/led_bar/led_matrix/seven_segment) migrada da equação
    // exponencial de `Diode`/`DiodeLegArray` antiga pro modelo piecewise REAL do LED
    // (`eLed::voltChanged()`), com propriedades Cor/Tensão Direta/Resistência de verdade -- achado
    // da auditoria de dispositivos 2026-07-13 (`.spec` seção 29): nenhum dos 5 tinha essas
    // propriedades antes (LED simples usava `Diode` puro, só com `saturationCurrent`; os outros 4
    // tinham `propertyDescriptors()` vazio). `applyLedProperties` aplica Color->Threshold->
    // Resistance NESSA ORDEM em cima de UM componente recém-construído -- Color tem efeito colateral
    // de re-derivar Threshold (igual ao `LedBase::setColorStr` real), então Threshold precisa vir
    // DEPOIS pra um valor customizado/salvo do usuário nunca ser sobrescrito pelo preset da cor (só o
    // valor de Threshold que sobrevive é o realmente salvo/editado, nunca um recálculo silencioso).
    auto applyLedProperties = [](components::DiodeLegArray& model, const ComponentParams& p) {
        const std::vector<PropertySchema> schema = components::DiodeLegArray::propertySchema();
        bindPropertyByName(model.properties(), "color", propertyOrDefault(p.properties, schemaById(schema, "color")));
        bindPropertyByName(model.properties(), "threshold",
                            propertyOrDefault(p.properties, schemaById(schema, "threshold")));
        bindPropertyByName(model.properties(), "resistance",
                            propertyOrDefault(p.properties, schemaById(schema, "resistance")));
    };
    // `outputs.led`: 1 perna só (2 pinos) da MESMA `DiodeLegArray` que os displays -- unifica a
    // família inteira numa só classe (nunca uma por typeId) e ganha `current()` de verdade (só
    // existe leitura de corrente por `getComponentCurrent`/IPC quando `legs.size()==1`).
    reg.registerFactory("outputs.led", [applyLedProperties](const ComponentParams& p) {
        const auto pos = p.pins<2>();
        std::vector<Pin> pins{Pin{pos[0].id.empty() ? "anode" : pos[0].id, pos[0].x, pos[0].y},
                              Pin{pos[1].id.empty() ? "cathode" : pos[1].id, pos[1].x, pos[1].y}};
        auto model = std::make_unique<components::DiodeLegArray>(
            "outputs.led", std::move(pins), std::vector<components::DiodeLegArray::Leg>{{0, 1}});
        applyLedProperties(*model, p);
        return model;
    });
    registerBuiltinMetadata("outputs.led", "Led", components::DiodeLegArray::propertySchema(), englishName("Led"),
                            components::DiodeLegArray::readoutFormat());
    // `stamp()` real (3 pernas de LED reais). Pinos fixos `[R, G, B, C]` (ver `component-catalog.json`)
    // -- `C` é CATODO comum (`ledrgb.cpp` real, `setComCathode(true)` é o default), R/G/B são os 3
    // anodos. Simplificação DOCUMENTADA (não escondida, `.spec` seção 29): real `LedRgb` tem
    // `Threshold_R/G/B`/`MaxCurrent_R/G/B`/`Resistance_R/G/B` (9 propriedades por-canal) +
    // `CommonCathode` (toggle pra Common Anode) -- aqui um único Cor/Tensão/Resistência uniforme pros
    // 3 canais, catodo comum fixo (sem modo Common Anode).
    reg.registerFactory("outputs.led_rgb", [applyLedProperties](const ComponentParams& p) {
        std::vector<Pin> pins = makePinVector(p, 4);
        std::vector<components::DiodeLegArray::Leg> legs{{0, 3}, {1, 3}, {2, 3}};
        auto model = std::make_unique<components::DiodeLegArray>("outputs.led_rgb", std::move(pins), std::move(legs));
        applyLedProperties(*model, p);
        return model;
    });
    registerBuiltinMetadata("outputs.led_rgb", "Led Rgb", components::DiodeLegArray::propertySchema(), englishName("Led Rgb"));
    // `ledbar.cpp` real: `m_pin.resize(m_size*2)` -- par P/N por LED (`pinP`/`pinN`), nunca 1 pino
    // por LED. Dois grupos independentes na MESMA propriedade `size`, ids `pin-P1..PN`/`pin-N1..NN`
    // (ordem P1..PN,N1..NN -- difere da intercalação do SimulIDE real, P1,N1,P2,N2,..., mas o `id`
    // é opaco pro Core; quem intercala pra bater com o desenho é o `dynamicLayout` da Extension,
    // que é livre pra escolher a própria ordem contanto que os MESMOS ids apareçam dos dois lados).
    // `stamp()` real -- cada par P_i/N_i vira uma perna de LED real, anodo=P, catodo=N (mesma
    // convenção de `ledbar.cpp`: `eLed` entre par P/N por índice). Cor/Tensão/Resistência uniformes
    // pra TODOS os segmentos de uma vez -- fiel ao real (`LedBar::setColorStr` aplica a MESMA cor a
    // todo `m_led[i]`, nunca por-segmento individual, ver `DiodeLegArray.hpp`).
    {
        const ComponentPinSpec ledBarPinSpec{
            {},
            {{"pin-P", "size", DynamicPinCountFn::Value, DynamicPinIndexMode::PerGroup},
             {"pin-N", "size", DynamicPinCountFn::Value, DynamicPinIndexMode::PerGroup}}};
        std::vector<PropertySchema> ledBarSchema{components::detail::numberSchema(
            "size", "Tamanho", "Leds", 8.0, 1.0, 1.0, PropertySchemaAffectsTopology | PropertySchemaAffectsPinCount, 32.0)};
        for (const PropertySchema& ledSchema : components::DiodeLegArray::propertySchema()) ledBarSchema.push_back(ledSchema);
        reg.registerFactory("outputs.led_bar", [ledBarPinSpec, applyLedProperties](const ComponentParams& p) {
            std::vector<Pin> pins = resolveDynamicPins(ledBarPinSpec, p.properties);
            const size_t size = pins.size() / 2;
            std::vector<components::DiodeLegArray::Leg> legs;
            legs.reserve(size);
            for (size_t i = 0; i < size; ++i) legs.push_back({i, size + i});
            auto model = std::make_unique<components::DiodeLegArray>("outputs.led_bar", std::move(pins), std::move(legs));
            applyLedProperties(*model, p);
            return model;
        });
        // `readoutFormat` registrado aqui pra sempre (não só quando `size==1`) -- `Led Bar` inteiro
        // compartilha 1 metadata estática, mas `DiodeLegArray::getState()`/`current()` já se
        // auto-limitam a `legs.size()==1` (ver DiodeLegArray.hpp). Instâncias com `size>1` só
        // devolvem `getState()` vazio (0 bytes), decodificado como "sem leitura" pela Extension --
        // sem regressão, e destrava o `__led_fill` (acender de verdade) pro caso comum de
        // `size==1` (LED onboard de placas como o ESP32 DevKitC).
        registerBuiltinMetadata("outputs.led_bar", "Led Bar", ledBarSchema, englishName("Led Bar"),
                                components::DiodeLegArray::readoutFormat());
    }
    // `ledmatrix.cpp` real: `m_pin[row]`/`m_pin[m_rows+col]` -- MESMA fórmula do `switches.keypad`
    // (rows+columns, nunca rows*columns). `stamp()` real: 1 perna de LED por INTERSEÇÃO linha×coluna
    // (`rows*columns` pernas, `getEpin(0)`=linha/anodo, `getEpin(1)`=coluna/catodo, mesma convenção
    // de `ledmatrix.cpp:87-88`), nunca uma perna por pino. Cor/Tensão/Resistência uniformes (real
    // `LedMatrix` também aplica um único Cor/Threshold/MaxCurrent/Resistance pra matriz inteira).
    {
        const ComponentPinSpec ledMatrixPinSpec{{}, {{"pin-", "rows"}, {"pin-", "columns"}}};
        std::vector<PropertySchema> ledMatrixSchema{
            components::detail::numberSchema("rows", "Linhas", "Leds", 8.0, 1.0, 1.0,
                                             PropertySchemaAffectsTopology | PropertySchemaAffectsPinCount, 16.0),
            components::detail::numberSchema("columns", "Colunas", "Leds", 8.0, 1.0, 1.0,
                                             PropertySchemaAffectsTopology | PropertySchemaAffectsPinCount, 16.0)};
        for (const PropertySchema& ledSchema : components::DiodeLegArray::propertySchema()) ledMatrixSchema.push_back(ledSchema);
        reg.registerFactory("outputs.led_matrix", [ledMatrixPinSpec, ledMatrixSchema, applyLedProperties](const ComponentParams& p) {
            const size_t rows = static_cast<size_t>(
                std::max(0.0, std::get<double>(propertyOrDefault(p.properties, schemaById(ledMatrixSchema, "rows")))));
            std::vector<Pin> pins = resolveDynamicPins(ledMatrixPinSpec, p.properties);
            const size_t columns = pins.size() >= rows ? pins.size() - rows : 0;
            std::vector<components::DiodeLegArray::Leg> legs;
            legs.reserve(rows * columns);
            for (size_t row = 0; row < rows; ++row)
                for (size_t col = 0; col < columns; ++col) legs.push_back({row, rows + col});
            auto model = std::make_unique<components::DiodeLegArray>("outputs.led_matrix", std::move(pins), std::move(legs));
            applyLedProperties(*model, p);
            return model;
        });
        registerBuiltinMetadata("outputs.led_matrix", "LedMatrix", ledMatrixSchema, englishName("LedMatrix"));
    }
    registerOutputState("outputs.max72xx_matrix", "Max72xx matrix", 5,
                        {components::detail::numberSchema("rows", "Linhas", "Leds", 8.0, 1.0, 1.0),
                         components::detail::numberSchema("columns", "Colunas", "Leds", 8.0, 1.0, 1.0)});
    registerOutputState("outputs.ws2812", "WS2812 Led", 3,
                        {components::detail::numberSchema("rows", "Linhas", "Leds", 1.0, 1.0, 1.0),
                         components::detail::numberSchema("columns", "Colunas", "Leds", 1.0, 1.0, 1.0)});
    // `stamp()` real -- 8 pernas de LED (a-g + ponto decimal, `pin-1..pin-8`) e um comum
    // (`pin-9`) por display, exatamente como `createDisplay(0)` em sevensegment.cpp. Cor/Tensão/
    // Resistência uniformes pros 8 segmentos (real
    // `SevenSegment` também aplica um único Threshold/MaxCurrent/Resistance/Color ao display
    // inteiro). `NumDisplays`/`Vertical_Pins`/`CommonCathode` do real `SevenSegment` NÃO portados
    // aqui -- documentado como pendência em `.spec` seção 29, não escondido.
    reg.registerFactory("outputs.seven_segment", [applyLedProperties](const ComponentParams& p) {
        std::vector<Pin> pins = makePinVector(p, 9);
        std::vector<components::DiodeLegArray::Leg> legs;
        for (size_t i = 0; i < 8; ++i) legs.push_back({i, 8}); // segmentos a-g + ponto -> commona (pin-9, índice 8)
        auto model = std::make_unique<components::DiodeLegArray>("outputs.seven_segment", std::move(pins), std::move(legs),
                                                                   2.4, 0.6);
        applyLedProperties(*model, p);
        return model;
    });
    registerBuiltinMetadata("outputs.seven_segment", "7 Segment", components::DiodeLegArray::propertySchema(),
                            englishName("7 Segment"));
    registerOutputState("outputs.hd44780", "Hd44780", 16, {});
    registerOutputState("outputs.aip31068_i2c", "Aip31068 I2C", 4, {});
    registerOutputState("outputs.pcd8544", "Pcd8544", 8, {});
    registerOutputState("outputs.ks0108", "KS0108", 20, {});
    registerOutputState("outputs.ssd1306", "SSD1306", 4, {});
    registerOutputState("outputs.sh1107", "Sh1107", 4, {});
    registerOutputState("outputs.st7735", "St7735", 8, {});
    registerOutputState("outputs.st7789", "St7789", 8, {});
    registerOutputState("outputs.ili9341", "Ili9341", 8, {});
    registerOutputState("outputs.gc9a01a", "GC9A01A", 8, {});
    registerOutputState("outputs.pcf8833", "Pcf8833", 8, {});
    // `stamp()` real (resistor de verdade, ver `components::Resistor`) -- antes `SimulidePassiveState`
    // (no-op), motor não drenava corrente nenhuma (achado de auditoria 2026-07-08). Simplificação
    // documentada: sem modelo de torque/rotação/back-EMF (`dcmotor.cpp` real tem isso), só a carga
    // resistiva do enrolamento -- eletricamente presente, não mais um circuito aberto.
    // Schema PRÓPRIO (não `Resistor::propertySchema()`, default 1000Ω -- valor genérico de resistor
    // avulso, não de um enrolamento de motor): achado ao converter pra `propertyOrDefault` -- a
    // metadata registrada pra `outputs.dc_motor` já usava `Resistor::propertySchema()` (default
    // 1000.0) enquanto a fábrica caía em 10.0 quando `resistance` vinha ausente -- os dois nunca
    // bateram. Corrigido com um schema dedicado, default 10.0 (mesma ordem de grandeza de um
    // enrolamento DC real), usado tanto na metadata quanto na validação de construção.
    std::vector<PropertySchema> dcMotorSchema{
        components::detail::numberSchema("resistance", "Resistência", "Ω", 10.0, 1e-9, 1.0, PropertySchemaShowOnSymbol)};
    reg.registerFactory("outputs.dc_motor", [dcMotorSchema](const ComponentParams& p) {
        const auto pos = makePins2(p, "lPin", "rPin");
        const double resistance = std::get<double>(propertyOrDefault(p.properties, dcMotorSchema.front()));
        return std::make_unique<components::Resistor>(pos, resistance);
    });
    registerBuiltinMetadata("outputs.dc_motor", "Dc Motor", dcMotorSchema, englishName("Dc Motor"));
    // Quatro meias-bobinas ligadas ao terminal comum, como o Stepper unipolar real. O modelo
    // continua resistivo (sem torque/back-EMF), mas preserva os cinco terminais elétricos.
    reg.registerFactory("outputs.stepper", [](const ComponentParams& p) {
        std::vector<Pin> pins = makePinVector(p, 5);
        const double resistance = std::get<double>(propertyOrDefault(p.properties, components::StepperWindings::propertySchema(10.0).front()));
        return std::make_unique<components::StepperWindings>(std::move(pins), resistance);
    });
    registerBuiltinMetadata("outputs.stepper", "Stepper", components::StepperWindings::propertySchema(10.0),
                            englishName("Stepper"));
    registerOutputState("outputs.servo", "Servo Motor", 3,
                        {components::detail::numberSchema("minPulse", "Pulso Minimo", "us", 1000.0, 1.0, 10.0),
                         components::detail::numberSchema("maxPulse", "Pulso Maximo", "us", 2000.0, 1.0, 10.0)});
    reg.registerFactory("outputs.audio_out", [&scheduler](const ComponentParams& p) {
        return components::AudioOut::create(scheduler,p.pinList,p.properties);
    });
    registerBuiltinMetadata("outputs.audio_out", "Audio Out", components::AudioOut::propertySchema(),
                            englishName("Audio Out"), components::AudioOut::readoutFormat(),std::nullopt,{"in","gnd"});
    // `stamp()` real (resistor de verdade) -- antes `SimulidePassiveState` (no-op), lâmpada era um
    // circuito aberto (achado de auditoria 2026-07-08). Sem modelo de resistência variável com
    // temperatura/corrente (`lamp.cpp` real tem isso) -- só a carga resistiva fixa.
    // Mesmo achado de `outputs.dc_motor` (ver comentário lá): metadata/fábrica usavam defaults
    // diferentes (`Resistor::propertySchema()`=1000Ω vs literal 100.0) -- schema dedicado agora.
    std::vector<PropertySchema> incandescentLampSchema{
        components::detail::numberSchema("resistance", "Resistência", "Ω", 100.0, 1e-9, 1.0, PropertySchemaShowOnSymbol)};
    reg.registerFactory("outputs.incandescent_lamp", [incandescentLampSchema](const ComponentParams& p) {
        const auto pos = makePins2(p, "p1", "p2");
        const double resistance = std::get<double>(propertyOrDefault(p.properties, incandescentLampSchema.front()));
        return std::make_unique<components::Resistor>(pos, resistance);
    });
    registerBuiltinMetadata("outputs.incandescent_lamp", "Incandescent lamp", incandescentLampSchema,
                            englishName("Incandescent lamp"));

    // ── Fontes (pasta "Sources" do SimulIDE) ────────────────────────────────────
    reg.registerFactory("sources.battery", [](const ComponentParams& p) {
        const std::vector<PropertySchema> schemas = components::Battery::propertySchema();
        const double voltage = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "voltage")));
        const double resistance = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "resistance")));
        return std::make_unique<components::Battery>(makePins2(p, "p1", "p2"), voltage, resistance);
    });
    registerBuiltinMetadata("sources.battery", "Bateria", components::Battery::propertySchema(), englishName("Battery"),
                            std::nullopt, std::nullopt, std::vector<std::string>{"p1", "p2"});

    reg.registerFactory("sources.rail", [](const ComponentParams& p) {
        const auto pos = p.pins<1>();
        const double voltage = std::get<double>(propertyOrDefault(p.properties, components::Rail::propertySchema().front()));
        return std::make_unique<components::Rail>(Pin{pos[0].id.empty() ? "out" : pos[0].id, pos[0].x, pos[0].y}, voltage);
    });
    registerBuiltinMetadata("sources.rail", "Trilho (Rail)", components::Rail::propertySchema(), englishName("Rail"),
                            std::nullopt, std::nullopt, std::vector<std::string>{"out"});

    reg.registerFactory("sources.fixed_volt", [](const ComponentParams& p) {
        const auto pos = p.pins<1>();
        const std::vector<PropertySchema> schemas = components::FixedVolt::propertySchema();
        const double voltage = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "voltage")));
        const bool out = std::get<bool>(propertyOrDefault(p.properties, schemaById(schemas, "out")));
        return std::make_unique<components::FixedVolt>(Pin{pos[0].id.empty() ? "out" : pos[0].id, pos[0].x, pos[0].y}, voltage, out);
    });
    registerBuiltinMetadata("sources.fixed_volt", "Tensão Fixa", components::FixedVolt::propertySchema(),
                            englishName("Fixed Voltage"), std::nullopt, std::nullopt, std::vector<std::string>{"out"});

    reg.registerFactory("sources.voltage_source", [](const ComponentParams& p) {
        const auto pos = p.pins<1>();
        const std::vector<PropertySchema> schemas = components::VoltSource::propertySchema();
        const double value = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "value")));
        const double minValue = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "minValue")));
        const double maxValue = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "maxValue")));
        return std::make_unique<components::VoltSource>(Pin{pos[0].id.empty() ? "out" : pos[0].id, pos[0].x, pos[0].y},
                                                         value, minValue, maxValue);
    });
    registerBuiltinMetadata("sources.voltage_source", "Fonte de Tensão Variável", components::VoltSource::propertySchema(),
                            englishName("Voltage Source"));

    reg.registerFactory("sources.current_source", [](const ComponentParams& p) {
        const auto pos = p.pins<1>();
        const std::vector<PropertySchema> schemas = components::CurrSource::propertySchema();
        const double value = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "value")));
        const double minValue = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "minValue")));
        const double maxValue = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "maxValue")));
        return std::make_unique<components::CurrSource>(Pin{pos[0].id.empty() ? "out" : pos[0].id, pos[0].x, pos[0].y},
                                                         value, minValue, maxValue);
    });
    registerBuiltinMetadata("sources.current_source", "Fonte de Corrente", components::CurrSource::propertySchema(),
                            englishName("Current Source"));

    reg.registerFactory("sources.controlled_source", [](const ComponentParams& p) {
        const auto pos = makePinVector(p, 4);
        const std::vector<PropertySchema> schemas = components::Csource::propertySchema();
        const bool controlPins = std::get<bool>(propertyOrDefault(p.properties, schemaById(schemas, "controlPins")));
        const bool currSource = std::get<bool>(propertyOrDefault(p.properties, schemaById(schemas, "currSource")));
        const bool currControl = std::get<bool>(propertyOrDefault(p.properties, schemaById(schemas, "currControl")));
        const double gain = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "gain")));
        const double voltage = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "voltage")));
        const double current = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "current")));
        return std::make_unique<components::Csource>(
            std::array<Pin, 4>{pos[0], pos[1], pos[2], pos[3]}, controlPins, currSource, currControl, gain, voltage, current);
    });
    registerBuiltinMetadata("sources.controlled_source", "Fonte Controlada", components::Csource::propertySchema(),
                            englishName("Controlled Source"));

    reg.registerFactory("sources.clock", [&scheduler](const ComponentParams& p) {
        const auto pos = p.pins<1>();
        const std::vector<PropertySchema> schemas = components::Clock::propertySchema();
        const double voltage = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "voltage")));
        const double freqHz = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "freqHz")));
        const bool alwaysOn = std::get<bool>(propertyOrDefault(p.properties, schemaById(schemas, "alwaysOn")));
        return std::make_unique<components::Clock>(scheduler, Pin{pos[0].id.empty() ? "out" : pos[0].id, pos[0].x, pos[0].y},
                                                    voltage, freqHz, alwaysOn);
    });
    registerBuiltinMetadata("sources.clock", "Clock", components::Clock::propertySchema(), englishName("Clock"));

    reg.registerFactory("sources.wave_gen", [&scheduler](const ComponentParams& p) {
        // Achado ao converter (fora do escopo desta rodada, registrado pra referência futura): o
        // construtor de `WaveGen` só aceita `freqHz` -- `waveType`/`phaseShift`/`duty`/`bipolar`/
        // `floating`/`semiAmplitude`/`midVoltage` (todas com schema e editáveis via
        // `propertyDescriptors()` DEPOIS de criado) NUNCA são lidas de `ComponentParams` na criação,
        // mesma classe de bug já corrigida em `Probe`/`SimulidePassiveState` -- um `.lsproj` salvo
        // com `bipolar=true` volta pro default `false` ao reabrir. Corrigir exigiria estender o
        // construtor ou chamar os setters aqui depois de construir -- deixado como achado, não
        // corrigido nesta rodada (o pedido era só converter `p.property()` já existente).
        const std::vector<PropertySchema> schemas = components::WaveGen::propertySchema();
        const double freqHz = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "freqHz")));
        return std::make_unique<components::WaveGen>(scheduler, makePins2(p, "out", "gnd"), freqHz);
    });
    registerBuiltinMetadata("sources.wave_gen", "Gerador de Onda", components::WaveGen::propertySchema(),
                            englishName("Wave Generator"));

    // ── Medidores (pasta "Meters" do SimulIDE) ──────────────────────────────────
    reg.registerFactory("meters.probe", [&scheduler](const ComponentParams& p) {
        const auto pos = p.pins<1>();
        // `showVolt`/`pauseOnChange` lidos aqui (não só do default do construtor) -- mesma correção
        // já aplicada a `SimulidePassiveState`: sem isto, reabrir um projeto salvo com
        // `pauseOnChange=true` silenciosamente voltaria pro default `false` (a instância só existe
        // de novo via este construtor, `propertyDescriptors()` nunca é chamado na criação).
        // `propertyOrDefault` (não `p.property()`) -- valida contra o schema antes de aceitar (achado
        // de auditoria arquitetural 2026-07-09, D4): um valor salvo corrompido/fora de faixa cai no
        // default com log em vez de ser aplicado sem checagem nenhuma.
        const auto schemas = components::Probe::propertySchema();
        const double threshold = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "threshold")));
        const bool showVolt = std::get<bool>(propertyOrDefault(p.properties, schemaById(schemas, "showVolt")));
        const bool pauseOnChange = std::get<bool>(propertyOrDefault(p.properties, schemaById(schemas, "pauseOnChange")));
        return std::make_unique<components::Probe>(scheduler, Pin{pos[0].id.empty() ? "in" : pos[0].id, pos[0].x, pos[0].y},
                                                    threshold, showVolt, pauseOnChange);
    });
    registerBuiltinMetadata("meters.probe", "Sonda (Probe)", components::Probe::propertySchema(), englishName("Probe"),
                            components::Probe::readoutFormat());

    reg.registerFactory("meters.ampmeter", [](const ComponentParams& p) {
        const auto pos = makePinVector(p, 3);
        const auto schemas = components::Ampmeter::propertySchema();
        const double resistance = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "resistance")));
        const std::string displayUnit = std::get<std::string>(propertyOrDefault(p.properties, schemaById(schemas, "displayUnit")));
        return std::make_unique<components::Ampmeter>(std::array<Pin, 3>{pos[0], pos[1], pos[2]}, resistance, displayUnit);
    });
    registerBuiltinMetadata("meters.ampmeter", "Amperímetro", components::Ampmeter::propertySchema(),
                            englishName("Ampmeter"), components::Ampmeter::readoutFormat());

    reg.registerFactory("meters.freqmeter", [&scheduler](const ComponentParams& p) {
        const auto pos = p.pins<1>();
        const double filter = std::get<double>(propertyOrDefault(p.properties, components::FreqMeter::propertySchema().front()));
        return std::make_unique<components::FreqMeter>(
            scheduler, Pin{pos[0].id.empty() ? "in" : pos[0].id, pos[0].x, pos[0].y}, filter);
    });
    registerBuiltinMetadata("meters.freqmeter", "Frequencímetro", components::FreqMeter::propertySchema(),
                            englishName("Frequency Meter"), components::FreqMeter::readoutFormat());

    reg.registerFactory("meters.oscope", [&scheduler](const ComponentParams& p) {
        const auto pos = makePinVector(p, components::Oscope::kPinCount);
        return std::make_unique<components::Oscope>(
            scheduler, std::array<Pin, components::Oscope::kPinCount>{pos[0], pos[1], pos[2], pos[3], pos[4]});
    });
    registerBuiltinMetadata("meters.oscope", "Osciloscópio", components::Oscope::propertySchema(),
                            englishName("Oscilloscope"), components::Oscope::readoutFormat());

    reg.registerFactory("meters.logic_analyzer", [&scheduler](const ComponentParams& p) {
        const auto pos = makePinVector(p, components::LogicAnalyzer::kChannelCount);
        std::array<Pin, components::LogicAnalyzer::kChannelCount> pins{};
        for (size_t i = 0; i < components::LogicAnalyzer::kChannelCount; ++i) pins[i] = pos[i];
        const std::vector<PropertySchema> schemas = components::LogicAnalyzer::propertySchema();
        const double thresholdRising = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "thresholdRising")));
        const double thresholdFalling = std::get<double>(propertyOrDefault(p.properties, schemaById(schemas, "thresholdFalling")));
        auto analyzer = std::make_unique<components::LogicAnalyzer>(scheduler, pins, thresholdRising, thresholdFalling);
        for (const char* property : {"sampleIntervalNs", "tunnels", "signalChannels"}) {
            const auto value = p.properties.find(property);
            if (value == p.properties.end()) continue;
            const PropertyBindResult result = bindPropertyByName(analyzer->properties(), property, value->second);
            if (!result.applied) throw std::invalid_argument(std::string(property) + ": " + result.error);
        }
        return analyzer;
    });
    registerBuiltinMetadata("meters.logic_analyzer", "Analisador Lógico", components::LogicAnalyzer::propertySchema(),
                            englishName("Logic Analyzer"), components::LogicAnalyzer::readoutFormat());

    reg.registerFactory("instruments.voltmeter", [](const ComponentParams& p) {
        const auto pos = makePinVector(p, 3);
        return std::make_unique<components::Voltmeter>(std::array<Pin, 3>{pos[0], pos[1], pos[2]});
    });
    registerBuiltinMetadata("instruments.voltmeter", "Voltímetro", components::Voltmeter::propertySchema(),
                            englishName("Voltmeter"), components::Voltmeter::readoutFormat());

    // "Bloco Programável FPGA" -- built-in, não plugin (ver `.spec/features/fpga-ghdl.md`): GHDL
    // é um PROCESSO externo comandado pelo Core, não uma DLL/SO carregada via
    // NativeDeviceProxy. Toda a configuração VHDL/toolchain chega FRESCA por instância via a
    // chave irmã "fpga" do payload de addComponent (ComponentParams.fpgaSources/fpgaTop/
    // fpgaStandard/fpgaPorts/fpgaGhdlBinary/fpgaVpiModulePath/fpgaCacheRootDir) -- a factory não
    // depende de nenhum estado mutável de sessão, então não importa que `registerBuiltinComponents`
    // rode antes de qualquer verbo IPC de config existir. Sem a chave `fpga`, a instância nasce
    // legitimamente com fontes/portas vazias; depois de `analyzeFpga`, a Extension reconstrói esta
    // mesma autoria com `fpgaPorts` derivados da entity.
    reg.registerFactory("digital.generic_fpga", [&scheduler](const ComponentParams& p) -> std::unique_ptr<IComponentModel> {
        fpga::GhdlBackendOptions options;
        options.ghdlBinary = p.fpgaGhdlBinary.empty() ? "ghdl" : p.fpgaGhdlBinary;
        options.vpiModulePath = p.fpgaVpiModulePath;
        options.cacheRootDir = p.fpgaCacheRootDir;
        options.sourceRootDir = p.fpgaSourceRootDir;
        auto backend = std::make_unique<fpga::GhdlBackend>(options);

        fpga::FpgaComponentConfig config;
        config.ports = p.fpgaPorts;
        config.sources = p.fpgaSources;
        config.topEntity = p.fpgaTop;
        config.standard = p.fpgaStandard.empty() ? "08" : p.fpgaStandard;
        return std::make_unique<fpga::FpgaComponent>(scheduler, std::move(backend), std::move(config));
    });
    registerBuiltinMetadata(
        "digital.generic_fpga",
        "Bloco Programável FPGA",
        std::vector<PropertySchema>{},
        R"json({"en":{"name":"Programmable FPGA Block"}})json");
    // Factory is owned by SimulationSession: the block starts with zero pins and publishes the
    // artifact-derived interface only while the simulation is stopped.
    registerBuiltinMetadata(
        "plc.instance",
        "PLC IEC 61131-3",
        std::vector<PropertySchema>{},
        R"json({"en":{"name":"IEC 61131-3 PLC"}})json");

    const auto registerIndustrial = [&](const char* typeId, const char* label,
                                        protocols::IndustrialComponentKind kind, const char* englishLabel) {
        reg.registerFactory(typeId, [&scheduler, protocolBus, kind](const ComponentParams& p) {
            return std::make_unique<protocols::IndustrialProtocolComponent>(
                kind, scheduler, protocolBus, makePins2(p, "value", "gnd"));
        });
        registerBuiltinMetadata(typeId, label,
            protocols::IndustrialProtocolComponent::propertySchema(kind),
            std::string{"{\"en\":{\"name\":\""} + englishLabel + "\"}}",
            protocols::IndustrialProtocolComponent::readoutFormat(), std::nullopt, {"value", "gnd"});
    };
    registerIndustrial("protocol.modbus.server", "Servidor Modbus", protocols::IndustrialComponentKind::ModbusServer,
                       "Modbus Server");
    registerIndustrial("protocol.modbus.client", "Cliente Modbus", protocols::IndustrialComponentKind::ModbusClient,
                       "Modbus Client");
    const auto registerHartTransport = [&](const char* typeId, const char* label,
                                           protocols::HartCommunicationComponent::Mode mode,
                                           const char* englishLabel) {
        reg.registerFactory(typeId, [&scheduler, mode](const ComponentParams& p) {
            return std::make_unique<protocols::HartCommunicationComponent>(mode, scheduler, p);
        });
        registerBuiltinMetadata(typeId, label, protocols::HartCommunicationComponent::propertySchema(mode),
            std::string{"{\"en\":{\"name\":\""} + englishLabel + "\"}}",
            protocols::HartCommunicationComponent::readoutFormat(), std::nullopt, {});
    };
    registerHartTransport("protocol.hart.udp", "UDP Port", protocols::HartCommunicationComponent::Mode::Udp, "UDP Port");

    // HART modem: the PC side of the loop, wired in series with the 4-20 mA
    // circuit. HART reaches a field device only as FSK on the wire.
    reg.registerFactory(protocols::HartModemComponent::kTypeId, [&scheduler](const ComponentParams& p) {
        return std::make_unique<protocols::HartModemComponent>(scheduler, p);
    });
    registerBuiltinMetadata(protocols::HartModemComponent::kTypeId, "Modem HART",
        protocols::HartModemComponent::propertySchema(), R"json({"en":{"name":"HART Modem"}})json",
        std::nullopt, std::nullopt, {"loop_plus", "loop_minus"});

    // Concrete SMAR HART field devices (FEAT: HART concrete devices). Each is the SAME
    // no second engine, no per-device C++ subclass -- differing only by the DevicePreset's default
    // property values (profile id, tag, and the Device Variable(s) exposed as Signal Graph ports via
    // hartVariablesJson). Wired transport only (Mode::Serial), matching the real devices'
    // point-to-point 4-20mA+HART loop (never WirelessHART).
    const auto registerHartDevice = [&](const char* typeId, const char* label,
                                        const protocols::HartCommunicationComponent::DevicePreset& preset,
                                        const char* englishLabel) {
        reg.registerFactory(typeId, [&scheduler, preset](const ComponentParams& p) {
            return std::make_unique<protocols::HartCommunicationComponent>(
                protocols::HartCommunicationComponent::Mode::Serial, scheduler, p, &preset);
        });
        registerBuiltinMetadata(typeId, label,
            protocols::HartCommunicationComponent::propertySchema(protocols::HartCommunicationComponent::Mode::Serial, &preset),
            std::string{"{\"en\":{\"name\":\""} + englishLabel + "\"}}",
            protocols::HartCommunicationComponent::readoutFormat(), std::nullopt,
            {"sensor_plus", "sensor_minus", "loop_plus", "loop_minus"});
    };
    registerHartDevice("protocol.hart.device.standard", "Dispositivo HART padrao",
        protocols::HartCommunicationComponent::standardFieldDevicePreset(),
        "Standard HART Field Device");
    registerHartDevice("protocol.hart.device.smar_ld301", "SMAR LD301 - Transmissor de Pressao Diferencial",
        protocols::HartCommunicationComponent::smarLd301Preset(),
        "SMAR LD301 - Differential Pressure Transmitter (SIMULATED)");
    registerHartDevice("protocol.hart.device.smar_tt301", "SMAR TT301 - Transmissor de Temperatura",
        protocols::HartCommunicationComponent::smarTt301Preset(),
        "SMAR TT301 - Temperature Transmitter (SIMULATED)");
    registerHartDevice("protocol.hart.device.smar_fy301", "SMAR FY301 - Posicionador de Valvula",
        protocols::HartCommunicationComponent::smarFy301Preset(),
        "SMAR FY301 - Valve Positioner (SIMULATED)");
}

} // namespace

// ── dispatch de mensagens IPC ──────────────────────────────────────────────────

namespace {

// jsonToPropertyValue/optionValueToString/parsePropertySchema(List)/parseReadoutFormat/
// parseInteractionKind/parsePinSpec/propertyValueToJson/propertySchemaToJson/readoutFormatToJson/
// interactionKindToJson: movidos pra registry::PropertyJson.hpp (achado de auditoria arquitetural
// 2026-07-09, D16) -- GlobalPluginCache::loadLibrary precisa do MESMO parser pra montar
// registry::ComponentMetadata a partir de `.lsdevice`, sem duplicar o vocabulário inteiro.

/** Resolve `propertySchema` de uma `ComponentMetadata` pra a língua pedida — implementação de
 * `lasecsimul.spec` seção 6.3.3 (fallback: solicitada → língua-base do manifesto → devolve a base
 * sem alteração se não houver tradução pra essa língua, nunca string vazia). Caminho rápido (sem cópia
 * nem parse de JSON) quando a língua pedida já é a língua-base ou não há `translations` nenhuma —
 * é o caso comum (maioria das chamadas não pede tradução, ou o componente não tem nenhuma). */
std::vector<PropertySchema> resolvePropertySchemaForLanguage(const registry::ComponentMetadata& meta,
                                                              const std::string& requestedLanguage) {
    if (requestedLanguage.empty() || requestedLanguage == meta.language || meta.translationsJson.empty()) {
        return meta.propertySchema;
    }
    nlohmann::json translations;
    try {
        translations = nlohmann::json::parse(meta.translationsJson);
    } catch (const std::exception&) {
        return meta.propertySchema; // translations malformado -- cai pra língua-base, nunca quebra
    }
    if (!translations.contains(requestedLanguage)) return meta.propertySchema;
    const nlohmann::json& translated = translations[requestedLanguage];
    const nlohmann::json* properties = translated.contains("properties") ? &translated["properties"] : nullptr;

    std::vector<PropertySchema> resolved = meta.propertySchema; // cópia -- a base nunca é alterada
    for (PropertySchema& schema : resolved) {
        if (!properties || !properties->contains(schema.id)) continue;
        const nlohmann::json& propertyTranslation = (*properties)[schema.id];
        if (propertyTranslation.contains("label")) schema.label = propertyTranslation.value("label", schema.label);
        if (propertyTranslation.contains("group")) schema.group = propertyTranslation.value("group", schema.group);
        if (propertyTranslation.contains("options") && propertyTranslation["options"].is_object()) {
            for (PropertyOption& option : schema.options) {
                const nlohmann::json& optionsTranslation = propertyTranslation["options"];
                if (optionsTranslation.contains(option.value)) {
                    option.label = optionsTranslation.value(option.value, option.label);
                }
            }
        }
    }
    return resolved;
}

struct ParsedPropertyError {
    std::string code;
    std::string message;
};

ParsedPropertyError parsePropertyError(const std::string& rawError) {
    const size_t separator = rawError.find('|');
    if (separator == std::string::npos) return {"unknown_property", rawError};
    return {rawError.substr(0, separator), rawError.substr(separator + 1)};
}

/** Parseia `subcircuits/library.json` (lista de `{typeId, manifest}`, mesmo padrão de
 * `devices/library.json`) e cada `.lssubcircuit` referenciado, registrando no `SubcircuitRegistry`
 * da sessão -- ver .spec/archive/legacy-v2/lasecsimul-subcircuits.spec, seções 1 e 7. Roda no mesmo verbo IPC
 * `loadDeviceLibrary` que já existe (seção 6): um `library.json` com `"devices"` cai no caminho de
 * plugin nativo (`GlobalPluginCache::loadLibrary`), um com `"subcircuits"` cai aqui -- os dois são checados
 * independentemente porque um `library.json` futuro poderia, em tese, ter as duas chaves. */
/** Lê UM `.lssubcircuit` e registra no `SubcircuitRegistry` -- corpo por-entrada que
 * `loadSubcircuitLibraryFile` sempre executou, fatorado aqui pra ser reutilizado também pelo verbo
 * IPC avulso `registerAdhocSubcircuit` (bloco genérico de subcircuito por caminho, sem exigir
 * `library.json`/registro prévio na paleta -- ver .spec/archive/legacy-v2/lasecsimul-subcircuits.spec seção 12).
 * `typeIdOverride` preserva o comportamento de sempre quando chamado a partir do loop de
 * `library.json` (typeId vem da ENTRADA do library.json, não do manifesto); quando vazio (caso do
 * verbo avulso), usa o `typeId` declarado dentro do próprio manifesto. Devolve o typeId
 * efetivamente registrado. */
struct RegisteredSubcircuitInfo {
    std::string typeId;
    nlohmann::json payload;
};

std::string canonicalPathString(const std::filesystem::path& path) {
    std::error_code ec;
    const std::filesystem::path canonical = std::filesystem::weakly_canonical(path, ec);
    return (ec ? std::filesystem::absolute(path) : canonical).lexically_normal().string();
}

std::string requiredString(const nlohmann::json& object, const char* key, const std::string& context) {
    if (!object.contains(key) || !object[key].is_string() || object[key].get<std::string>().empty()) {
        throw std::runtime_error(context + " sem campo string obrigatorio '" + key + "'");
    }
    return object[key].get<std::string>();
}

const nlohmann::json& requiredArray(const nlohmann::json& object, const char* key, const std::string& context) {
    if (!object.contains(key) || !object[key].is_array()) {
        throw std::runtime_error(context + " sem array obrigatorio '" + key + "'");
    }
    return object[key];
}

struct WireEndpointsJson {
    std::string fromComponentId;
    std::string fromPinId;
    std::string toComponentId;
    std::string toPinId;
};

/** Forma única de "fio" em JSON -- `{from:{componentId,pinId}, to:{componentId,pinId}}` -- usada
 * tanto pelo manifesto `.lssubcircuit` (`wires[]`) quanto pelos verbos IPC ao vivo
 * `connectWire`/`disconnectWire`. Antes existiam DUAS formas (achado de auditoria arquitetural
 * 2026-07-09, D14): a IPC ao vivo usava uma forma achatada própria
 * (`componentA`/`pinIdA`/`componentB`/`pinIdB`) enquanto o arquivo já usava esta forma aninhada --
 * mesma entidade lógica, dois parsers. Unificado nesta forma (não a achatada) porque já era o
 * formato do arquivo, já é o modelo interno de fio da Webview (`WebviewWireModel.from`/`.to`) e já
 * é o que `.spec/archive/legacy-v2/lasecsimul-subcircuits.spec` documenta -- eliminar a segunda forma, não escolher
 * a "melhor" das duas do zero. */
WireEndpointsJson parseWireEndpoints(const nlohmann::json& wireJson, const std::string& context) {
    if (!wireJson.contains("from") || !wireJson["from"].is_object() || !wireJson.contains("to") ||
        !wireJson["to"].is_object()) {
        throw std::runtime_error(context + " sem endpoints from/to objetos");
    }
    WireEndpointsJson endpoints;
    endpoints.fromComponentId = requiredString(wireJson["from"], "componentId", context + ".from");
    endpoints.fromPinId = requiredString(wireJson["from"], "pinId", context + ".from");
    endpoints.toComponentId = requiredString(wireJson["to"], "componentId", context + ".to");
    endpoints.toPinId = requiredString(wireJson["to"], "pinId", context + ".to");
    return endpoints;
}

/**
 * Subsistemas internos (docs/59): a tabela `subsystems` de um manifesto vira definições registradas no
 * espaço de nomes do arquivo (`subsystem.x@<typeId do arquivo>`), dependências antes, e os typeIds dos
 * componentes que as usam são reescritos -- o MESMO contrato de
 * `extension/src/ui/webview/subsystemModel.ts::flattenExternalSystem`. Sem isto, um `.lssubcircuit`
 * carregado direto pelo Core (`library.json`) com subsistema interno falhava com "Unknown component
 * typeId: subsystem.*" -- caso das conversões compostas da biblioteca de blocos (docs/68).
 */
std::vector<nlohmann::json> flattenInternalSubsystems(nlohmann::json& manifest, const std::string& mainTypeId) {
    std::vector<nlohmann::json> ordered;
    if (!manifest.contains("subsystems")) return ordered;
    const nlohmann::json table = manifest["subsystems"];
    manifest.erase("subsystems");
    if (!table.is_array()) throw std::runtime_error("subsystems do manifesto deve ser array: " + mainTypeId);
    std::unordered_map<std::string, std::string> renamed;
    std::unordered_map<std::string, const nlohmann::json*> byTypeId;
    for (const auto& entry : table) {
        if (!entry.is_object()) throw std::runtime_error("subsystems[] deve conter objetos: " + mainTypeId);
        const std::string id = requiredString(entry, "typeId", "subsystems[]");
        renamed[id] = id + "@" + mainTypeId;
        byTypeId[id] = &entry;
    }
    const auto rewrite = [&](nlohmann::json& components) {
        if (!components.is_array()) return;
        for (auto& component : components) {
            if (!component.is_object() || !component.contains("typeId") || !component["typeId"].is_string()) continue;
            const auto it = renamed.find(component["typeId"].get<std::string>());
            if (it != renamed.end()) component["typeId"] = it->second;
        }
    };
    std::unordered_set<std::string> done, visiting;
    std::function<void(const std::string&)> visit = [&](const std::string& id) {
        if (done.count(id)) return;
        if (!visiting.insert(id).second) throw std::runtime_error("subsistemas internos com referencia recursiva: " + id);
        const nlohmann::json& entry = *byTypeId.at(id);
        if (entry.contains("components") && entry["components"].is_array())
            for (const auto& component : entry["components"])
                if (component.is_object() && component.contains("typeId") && component["typeId"].is_string() &&
                    byTypeId.count(component["typeId"].get<std::string>()))
                    visit(component["typeId"].get<std::string>());
        nlohmann::json copy = entry;
        copy.erase("subsystems");
        copy["typeId"] = renamed.at(id);
        if (!copy.contains("schemaVersion")) copy["schemaVersion"] = 3;
        if (copy.contains("components")) rewrite(copy["components"]);
        ordered.push_back(std::move(copy));
        visiting.erase(id);
        done.insert(id);
    };
    for (const auto& entry : table) visit(entry["typeId"].get<std::string>());
    if (manifest.contains("components")) rewrite(manifest["components"]);
    return ordered;
}

RegisteredSubcircuitInfo registerSubcircuitFromManifestJson(nlohmann::json manifest,
                                                            const std::filesystem::path& manifestPath,
                                                            registry::SubcircuitRegistry& subcircuits,
                                                            const std::string& typeIdOverride,
                                                            bool allowReplace,
                                                            bool returnPayload);

RegisteredSubcircuitInfo registerSubcircuitFromManifestRich(const std::filesystem::path& manifestPath,
                                                            registry::SubcircuitRegistry& subcircuits,
                                                            const std::string& typeIdOverride = {},
                                                            bool allowReplace = true,
                                                            bool returnPayload = true) {
    std::ifstream manifestFile(manifestPath);
    if (!manifestFile) throw std::runtime_error("manifesto de subcircuito (.lssubcircuit) nao encontrado: " + manifestPath.string());
    nlohmann::json manifest;
    manifestFile >> manifest;
    if (!manifest.is_object()) throw std::runtime_error("manifesto de subcircuito deve ser um objeto JSON: " + manifestPath.string());
    return registerSubcircuitFromManifestJson(std::move(manifest), manifestPath, subcircuits, typeIdOverride, allowReplace, returnPayload);
}

RegisteredSubcircuitInfo registerSubcircuitFromManifestJson(nlohmann::json manifest,
                                                            const std::filesystem::path& manifestPath,
                                                            registry::SubcircuitRegistry& subcircuits,
                                                            const std::string& typeIdOverride,
                                                            bool allowReplace,
                                                            bool returnPayload) {
    if (!manifest.contains("schemaVersion") || !manifest["schemaVersion"].is_number_integer()) {
        throw std::runtime_error("manifesto de subcircuito sem schemaVersion inteiro: " + manifestPath.string());
    }
    const int schemaVersion = manifest["schemaVersion"].get<int>();
    if (schemaVersion != 3) {
        // Refatoracao Subcircuito/Simbolo/Icone (ruptura de compatibilidade autorizada, sem migracao
        // automatica nesta etapa): schemaVersion 1/2 (chave "package", sem exposedComponents[]) e
        // rejeitado de forma controlada, nunca meio-registrado.
        throw std::runtime_error("schemaVersion de subcircuito nao suportado (" + std::to_string(schemaVersion) +
                                  ") -- este subcircuito precisa ser convertido para o novo modelo (schemaVersion 3).");
    }

    const std::string typeId = !typeIdOverride.empty() ? typeIdOverride : requiredString(manifest, "typeId", "manifesto de subcircuito");
    for (nlohmann::json& internal : flattenInternalSubsystems(manifest, typeId))
        (void)registerSubcircuitFromManifestJson(std::move(internal), manifestPath, subcircuits, {}, true, false);
    const std::string sourcePath = canonicalPathString(manifestPath);
    const registry::SubcircuitDefinition* existing = subcircuits.find(typeId);
    const bool sameSourceReload = existing && !existing->sourcePath.empty() && existing->sourcePath == sourcePath;
    if (existing && !allowReplace && !sameSourceReload) {
        throw std::runtime_error("typeId de subcircuito duplicado: " + typeId + " (ja registrado em " +
                                 (existing->sourcePath.empty() ? std::string{"fonte nao informada"} : existing->sourcePath) + ")");
    }
    const bool replacing = existing != nullptr;

    const nlohmann::json& componentsJson = requiredArray(manifest, "components", "manifesto de subcircuito");
    const bool canonicalTopology = manifest.contains("topology") && manifest["topology"].is_object();
    const nlohmann::json wiresJson = canonicalTopology
        ? requiredArray(manifest["topology"], "conductors", "topology de subcircuito")
        : requiredArray(manifest, "wires", "manifesto de subcircuito");
    const nlohmann::json& interfaceJson = requiredArray(manifest, "interface", "manifesto de subcircuito");

    registry::SubcircuitDefinition def;
    def.typeId = typeId;
    def.name = manifest.value("name", typeId);
    def.sourcePath = sourcePath;
    // "symbol" (schemaVersion 3) substitui "package" -- opaco pro Core (só cross-valida pins[] vs
    // interface[].pinId abaixo, nunca inspeciona geometria/aparência).
    def.packageJson = manifest.contains("symbol") ? manifest["symbol"].dump() : "{}";

    std::unordered_set<std::string> componentIds;
    std::unordered_set<std::string> topologyNodeIds;
    std::unordered_set<std::string> tunnelNames;
    for (const auto& compJson : componentsJson) {
        if (!compJson.is_object()) throw std::runtime_error("components[] deve conter objetos em " + sourcePath);
        registry::SubcircuitComponentDef comp;
        comp.id = requiredString(compJson, "id", "components[]");
        comp.typeId = requiredString(compJson, "typeId", "components[]");
        // Camada de supervisório (`graphics.*`) é autoria/Extension, nunca runtime: FEAT-008 diz
        // que assets e bindings pertencem à autoria e que o Core só publica valores. Um tanque ou
        // um rótulo não tem factory (nem deve ter) -- filtrar aqui é o mesmo tratamento que
        // `connectors.junction` já recebe logo abaixo, e mantém o Core sem nenhum conceito visual.
        if (comp.typeId.rfind("graphics.", 0) == 0) continue;
        if (!componentIds.insert(comp.id).second) throw std::runtime_error("id de componente duplicado no subcircuito: " + comp.id);
        if (compJson.contains("properties") && !compJson["properties"].is_object()) {
            throw std::runtime_error("properties de componente deve ser objeto: " + comp.id);
        }
        comp.propertiesJson = compJson.contains("properties") ? compJson["properties"].dump() : "{}";
        if ((comp.typeId == "connectors.tunnel" || comp.typeId == "connectors.signal_tunnel") &&
            compJson.contains("properties") && compJson["properties"].is_object()) {
            const auto& properties = compJson["properties"];
            if (properties.contains("name") && properties["name"].is_string() && !properties["name"].get<std::string>().empty()) {
                tunnelNames.insert(properties["name"].get<std::string>());
            }
        }
        if (comp.typeId == "connectors.junction") topologyNodeIds.insert(comp.id);
        else def.components.push_back(std::move(comp));
    }

    if (canonicalTopology) {
        for (const auto& nodeJson : requiredArray(manifest["topology"], "nodes", "topology de subcircuito")) {
            const std::string nodeId = requiredString(nodeJson, "id", "topology.nodes[]");
            if (!componentIds.insert(nodeId).second) throw std::runtime_error("id topológico duplicado: " + nodeId);
            topologyNodeIds.insert(nodeId);
        }
    }

    for (const auto& wireJson : wiresJson) {
        if (!wireJson.is_object()) throw std::runtime_error("wires[] deve conter objetos em " + sourcePath);
        WireEndpointsJson endpoints;
        if (canonicalTopology) {
            const auto parseEndpoint = [&](const nlohmann::json& endpoint, const char* side, std::string& componentId, std::string& pinId) {
                if (!endpoint.is_object()) throw std::runtime_error(std::string("endpoint ") + side + " inválido");
                const std::string kind = endpoint.value("kind", std::string{});
                if (kind == "node") { componentId = requiredString(endpoint, "nodeId", side); pinId = "pin-1"; }
                else if (kind == "port") { componentId = requiredString(endpoint, "componentId", side); pinId = requiredString(endpoint, "pinId", side); }
                else throw std::runtime_error(std::string("endpoint ") + side + " com kind inválido");
            };
            parseEndpoint(wireJson.at("from"), "from", endpoints.fromComponentId, endpoints.fromPinId);
            parseEndpoint(wireJson.at("to"), "to", endpoints.toComponentId, endpoints.toPinId);
        } else {
            endpoints = parseWireEndpoints(wireJson, "wire em " + sourcePath);
        }
        registry::SubcircuitWireDef wire;
        wire.fromComponentId = endpoints.fromComponentId;
        wire.fromPinId = endpoints.fromPinId;
        wire.toComponentId = endpoints.toComponentId;
        wire.toPinId = endpoints.toPinId;
        if (!componentIds.contains(wire.fromComponentId)) {
            throw std::runtime_error("wire referencia componente inexistente: " + wire.fromComponentId);
        }
        if (!componentIds.contains(wire.toComponentId)) {
            throw std::runtime_error("wire referencia componente inexistente: " + wire.toComponentId);
        }
        def.wires.push_back(std::move(wire));
    }

    // Junction é sintaxe topológica do arquivo, nunca componente de simulação. Achata cada rede em
    // uma árvore de N-1 arestas entre portas reais e remove todos os endpoints de nó artificial.
    if (!topologyNodeIds.empty()) {
        constexpr char separator = '\x1f';
        const auto key = [separator](const std::string& componentId, const std::string& pinId) {
            return componentId + std::string(1, separator) + pinId;
        };
        std::unordered_map<std::string, std::vector<std::string>> adjacency;
        for (const auto& wire : def.wires) {
            const std::string a = key(wire.fromComponentId, wire.fromPinId);
            const std::string b = key(wire.toComponentId, wire.toPinId);
            adjacency[a].push_back(b); adjacency[b].push_back(a);
        }
        std::unordered_set<std::string> visited;
        std::vector<registry::SubcircuitWireDef> flattened;
        for (const auto& [start, unused] : adjacency) {
            (void)unused;
            if (visited.contains(start)) continue;
            std::vector<std::string> stack{start}; visited.insert(start);
            std::vector<std::pair<std::string, std::string>> ports;
            while (!stack.empty()) {
                std::string current = std::move(stack.back()); stack.pop_back();
                const size_t split = current.find(separator);
                const std::string componentId = current.substr(0, split);
                const std::string pinId = current.substr(split + 1);
                if (!topologyNodeIds.contains(componentId)) ports.emplace_back(componentId, pinId);
                for (const std::string& next : adjacency[current]) if (visited.insert(next).second) stack.push_back(next);
            }
            if (ports.size() < 2) continue;
            for (size_t i = 1; i < ports.size(); ++i) flattened.push_back({ports[0].first, ports[0].second, ports[i].first, ports[i].second});
        }
        def.wires = std::move(flattened);
    }

    nlohmann::json exportedInterface = nlohmann::json::array();
    nlohmann::json pinIds = nlohmann::json::array();
    std::unordered_set<std::string> interfacePinIds;
    for (const auto& ifaceJson : interfaceJson) {
        if (!ifaceJson.is_object()) throw std::runtime_error("interface[] deve conter objetos em " + sourcePath);
        registry::SubcircuitInterfaceDef iface;
        iface.pinId = requiredString(ifaceJson, "pinId", "interface[]");
        iface.label = ifaceJson.value("label", iface.pinId);
        iface.internalTunnel = requiredString(ifaceJson, "internalTunnel", "interface[]");
        iface.domain = ifaceJson.value("domain", std::string{"electrical"});
        iface.direction = ifaceJson.value("direction", std::string{"inout"});
        iface.valueType = ifaceJson.value("valueType", std::string{"Real"});
        const int interfaceWidth = ifaceJson.value("width", 1);
        iface.unit = ifaceJson.value("unit", std::string{});
        if (iface.domain != "electrical" && iface.domain != "signal") {
            throw std::runtime_error("interface com domain invalido: " + iface.pinId);
        }
        if (iface.direction != "in" && iface.direction != "out" && iface.direction != "inout") {
            throw std::runtime_error("interface com direction invalida: " + iface.pinId);
        }
        if (iface.valueType != "Real" && iface.valueType != "Bool" && iface.valueType != "Int64") {
            throw std::runtime_error("interface com valueType invalido: " + iface.pinId);
        }
        if (interfaceWidth < 1 || interfaceWidth > 64) {
            throw std::runtime_error("interface com width fora de 1..64: " + iface.pinId);
        }
        iface.width = static_cast<uint16_t>(interfaceWidth);
        if (!interfacePinIds.insert(iface.pinId).second) throw std::runtime_error("pinId duplicado na interface: " + iface.pinId);
        if (!tunnelNames.contains(iface.internalTunnel)) {
            throw std::runtime_error("interface referencia tunnel interno inexistente: " + iface.internalTunnel);
        }
        if (returnPayload) {
            exportedInterface.push_back({{"pinId", iface.pinId}, {"label", iface.label},
                                         {"internalTunnel", iface.internalTunnel}, {"domain", iface.domain},
                                         {"direction", iface.direction}, {"valueType", iface.valueType},
                                         {"width", iface.width}, {"unit", iface.unit}});
            pinIds.push_back(iface.pinId);
        }
        def.interfaceDefs.push_back(std::move(iface));
    }

    if (manifest.contains("symbol")) {
        if (!manifest["symbol"].is_object()) throw std::runtime_error("symbol de subcircuito deve ser objeto: " + typeId);
        if (manifest["symbol"].contains("pins")) {
            const nlohmann::json& symbolPins = manifest["symbol"]["pins"];
            if (!symbolPins.is_array()) throw std::runtime_error("symbol.pins deve ser array: " + typeId);
            std::unordered_set<std::string> symbolPinIds;
            for (const auto& pinJson : symbolPins) {
                if (!pinJson.is_object()) throw std::runtime_error("symbol.pins[] deve conter objetos: " + typeId);
                const std::string pinId = requiredString(pinJson, "id", "symbol.pins[]");
                if (!symbolPinIds.insert(pinId).second) throw std::runtime_error("symbol.pins id duplicado: " + pinId);
                if (!interfacePinIds.contains(pinId)) throw std::runtime_error("symbol.pins referencia pin fora da interface: " + pinId);
            }
        }
    }

    subcircuits.registerDefinition(std::move(def), true);
    if (!returnPayload) return {typeId, nlohmann::json::object()};
    // A registry pode migrar túneis de sinal de arquivos antigos. O payload
    // precisa anunciar a interface já normalizada que o runtime vai executar.
    exportedInterface = nlohmann::json::array();
    for (const auto& iface : subcircuits.find(typeId)->interfaceDefs) {
        exportedInterface.push_back({{"pinId", iface.pinId}, {"label", iface.label},
                                     {"internalTunnel", iface.internalTunnel}, {"domain", iface.domain},
                                     {"direction", iface.direction}, {"valueType", iface.valueType},
                                     {"width", iface.width}, {"unit", iface.unit}});
    }

    nlohmann::json payload{
        {"status", replacing ? "reloaded" : "registered"},
        {"replaced", replacing},
        {"typeId", typeId},
        {"name", manifest.value("name", typeId)},
        {"path", sourcePath},
        {"interface", exportedInterface},
        {"pinIds", pinIds},
        {"pinCount", pinIds.size()},
        // Só alcançável via `registerAdhocSubcircuit` (payload de resposta) -- sem chamador TS vivo
        // hoje (`registerAdhocSubcircuitDefinition`, a única em uso, ignora o payload inteiro).
        // Mantido em paridade de nome com "symbol" só por consistência, não por uso real.
        {"symbol", manifest.contains("symbol") ? manifest["symbol"] : nlohmann::json(nullptr)},
        {"logicSymbolPackage", manifest.contains("logicSymbolPackage") ? manifest["logicSymbolPackage"] : nlohmann::json(nullptr)},
        {"defaultProperties", manifest.contains("defaultProperties") && manifest["defaultProperties"].is_object() ? manifest["defaultProperties"] : nlohmann::json::object()},
        {"propertySchema", manifest.contains("propertySchema") && manifest["propertySchema"].is_array() ? manifest["propertySchema"] : nlohmann::json::array()},
        {"translations", manifest.contains("translations") && manifest["translations"].is_object() ? manifest["translations"] : nlohmann::json::object()},
        {"language", manifest.contains("language") && manifest["language"].is_string() ? manifest["language"] : nlohmann::json(nullptr)},
        {"folderPath", manifest.contains("folderPath") && (manifest["folderPath"].is_array() || manifest["folderPath"].is_string()) ? manifest["folderPath"] : nlohmann::json(nullptr)},
        {"icon", manifest.contains("icon") && manifest["icon"].is_string() ? manifest["icon"] : nlohmann::json(nullptr)},
        {"iconPath", manifest.contains("iconPath") && manifest["iconPath"].is_string() ? manifest["iconPath"] : nlohmann::json(nullptr)}};
    return {typeId, std::move(payload)};
}

void loadSubcircuitLibraryFile(const std::filesystem::path& libraryJsonPath, registry::SubcircuitRegistry& subcircuits) {
    std::ifstream libraryFile(libraryJsonPath);
    if (!libraryFile) throw std::runtime_error("library.json não encontrado: " + libraryJsonPath.string());
    nlohmann::json library;
    libraryFile >> library;

    if (!library.contains("subcircuits") || !library["subcircuits"].is_array()) return;
    const std::filesystem::path libraryDir = libraryJsonPath.parent_path();

    for (const auto& entry : library["subcircuits"]) {
        const std::string typeId = entry.value("typeId", std::string{});
        const std::string manifestRelative = entry.value("manifest", std::string{});
        if (typeId.empty() || manifestRelative.empty()) continue;
        (void)registerSubcircuitFromManifestRich(libraryDir / manifestRelative, subcircuits, typeId, true, false);
    }
}

// loadDeviceLibraryFile/loadMcuLibraryFile: movidos pra GlobalPluginCache::loadLibrary
// (achado de auditoria arquitetural 2026-07-09, D16) -- é GlobalPluginCache quem tem loader()
// E metadata() E os mapas setActive*Module pra publicar de fato; PluginLoader::scanDirectory
// permanece deliberadamente estreito (só carrega UM binário validado, não conhece
// ComponentMetadataRegistry), ver PluginLoader.hpp.

} // namespace

namespace {

plc::PlcNativeModule plcModuleFromJson(const nlohmann::json& value) {
    if (!value.is_object()) throw std::invalid_argument("module PLC deve ser um objeto");
    plc::PlcNativeModule module;
    module.formatVersion = value.value("formatVersion", 0u);
    module.workerProtocolVersion = value.value("workerProtocolVersion", 0u);
    module.targetPlatform = value.value("targetPlatform", std::string{});
    module.targetArch = value.value("targetArch", std::string{});
    module.strucppVersion = value.value("strucppVersion", std::string{});
    module.runtimeRevision = value.value("runtimeRevision", std::string{});
    module.cxxToolchainVersion = value.value("cxxToolchainVersion", std::string{});
    module.sourceHash = value.value("sourceHash", std::string{});
    module.artifactHash = value.value("artifactHash", std::string{});
    module.nativeBinaryRef = value.value("nativeBinaryRef", std::string{});
    module.programName = value.value("programName", std::string{});
    module.configurationName = value.value("configurationName", std::string{});
    if (value.contains("retainLayout") && value["retainLayout"].is_array()) {
        for (const auto& name : value["retainLayout"]) {
            if (name.is_string()) module.retainLayout.push_back(name.get<std::string>());
        }
    }
    if (value.contains("taskTable") && value["taskTable"].is_array()) {
        for (const auto& encoded : value["taskTable"]) {
            module.taskTable.push_back({encoded.value("name", std::string{}), encoded.value("intervalNs", int64_t{0}),
                                        encoded.value("priority", int32_t{0}), encoded.value("eventVariable", std::string{})});
        }
    }
    if (value.contains("programInstances") && value["programInstances"].is_array()) {
        for (const auto& encoded : value["programInstances"]) {
            module.programInstances.push_back({encoded.value("instanceName", std::string{}),
                                               encoded.value("taskName", std::string{}),
                                               encoded.value("programName", std::string{})});
        }
    }
    if (value.contains("exportedIo") && value["exportedIo"].is_array()) {
        for (const auto& encoded : value["exportedIo"]) {
            module.exportedIo.push_back({encoded.value("ioId", std::string{}), encoded.value("name", std::string{}),
                                         encoded.value("direction", std::string{}), encoded.value("iecType", std::string{})});
        }
    }
    if (value.contains("debugMap") && value["debugMap"].is_array()) {
        for (const auto& encoded : value["debugMap"]) {
            module.debugMap.push_back({encoded.value("generatedLine", 0u), encoded.value("sourceFile", std::string{}),
                                       encoded.value("sourceLine", 0u)});
        }
    }
    return module;
}

OutgoingResponse handleMessage(const IncomingMessage& msg, SimulationSession& session,
                                IpcServer& server, GlobalPluginCache& pluginCache) {
    OutgoingResponse resp;
    resp.id = msg.id;

    // ── hello ──────────────────────────────────────────────────────────────────
    if (msg.type == "hello") {
        resp.ok = true;
        resp.payloadJson = nlohmann::json{
            {"serverVersion", LASECSIMUL_CORE_VERSION},
            {"protocolVersion", PROTOCOL_VERSION},
        }.dump();
        return resp;
    }

    // ── shutdown ───────────────────────────────────────────────────────────────
    if (msg.type == "shutdown") {
        session.shutdown();
        server.shutdown();
        resp.ok = true;
        return resp;
    }

    // ── controle de simulação ──────────────────────────────────────────────────
    if (msg.type == "start") {
        // start() is idempotent while the worker is already running, so a
        // Core-side pause must be released explicitly before restarting it.
        session.beginExecutionIfNeeded();
        const uint64_t attemptedId = session.runtimeState().sessionExecutionId;
        try {
            // A deterministic launch can register all MCU instances before the
            // worker advances any virtual time. The default still resumes.
            const auto options = msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            if (options.value("startPaused", false)) session.scheduler().pause();
            else session.scheduler().resume();
            session.scheduler().start();
        } catch (...) {
            session.abortExecutionIfCurrent(attemptedId);
            throw;
        }
        resp.ok = true;
        return resp;
    }
    if (msg.type == "pause") {
        session.scheduler().pause();
        resp.ok = true;
        return resp;
    }
    if (msg.type == "setPauseCondition") {
        try {
            const nlohmann::json payload = nlohmann::json::parse(msg.payloadJson.empty() ? "{}" : msg.payloadJson);
            session.scheduler().step(0); // resolve topologia/ponto inicial antes da validação semântica
            const std::string ownerId = payload.value("ownerId", std::string{"global"});
            const std::string expression = payload.value("expression", std::string{});
            session.setPauseCondition(ownerId, expression);
            resp.ok = true;
            resp.payloadJson = nlohmann::json{{"ownerId", ownerId}, {"expression", expression}}.dump();
        } catch (const PauseExpressionError& error) {
            resp.ok = false;
            resp.error = "Erro na condição de pausa, coluna " + std::to_string(error.column) + ": " + error.what();
            resp.payloadJson = nlohmann::json{{"errorCode","pause_condition_syntax"},{"column",error.column}}.dump();
        } catch (const std::exception& error) {
            resp.ok = false;
            resp.error = std::string("Erro na condição de pausa: ") + error.what();
            resp.payloadJson = nlohmann::json{{"errorCode","pause_condition_symbol"}}.dump();
        }
        return resp;
    }
    if (msg.type == "stop") {
        session.stopSimulation();
        resp.ok = true;
        return resp;
    }
    if (msg.type == "step") {
        // `Scheduler::step(deltaNs)` já existe e é usado por `mcu_controller_real_qemu_test`/etc --
        // só faltava ligar o verbo IPC nele (achado de auditoria 2026-07-08: "step não implementado"
        // era falso, o mecanismo real já existia, só não estava exposto). `deltaNs` no payload
        // (`{"deltaNs": N}`), default 1000ns (passo mínimo, avança e assenta uma única vez).
        uint64_t deltaNs = 1000;
        try {
            if (!msg.payloadJson.empty()) {
                const nlohmann::json payload = nlohmann::json::parse(msg.payloadJson);
                if (payload.contains("deltaNs") && payload["deltaNs"].is_number()) deltaNs = payload["deltaNs"].get<uint64_t>();
            }
        } catch (const std::exception&) {
            // payload malformado -- segue com o default, mesma tolerância de outros handlers que só
            // leem campos opcionais do JSON.
        }
        session.scheduler().step(deltaNs);
        resp.ok = true;
        return resp;
    }
    if (msg.type == "inspectCheckedMcu") {
        try {
            const auto payload=nlohmann::json::parse(msg.payloadJson);
            if(!payload.is_object())throw std::invalid_argument("unsupported checked MCU profile");
            for(const auto& item:payload.items())if(item.key()!="profile" && item.key()!="chipDescriptor")throw std::invalid_argument("unknown checked MCU inspection field");
            const auto profile=payload.at("profile").get<std::string>();
            const auto info=mcu::lqemu::inspectCheckedMcuProfile(std::filesystem::u8path(payload.at("chipDescriptor").get<std::string>()),profile);
            auto serial=nlohmann::json::array();
            for(const auto& port:info.serialPorts)serial.push_back({{"label",port.label},{"usartIndex",port.usartIndex},{"canInjectRx",port.canInjectRx}});
            resp.ok=true;resp.payloadJson=nlohmann::json{{"profile",profile},{"model",info.model},{"pinIds",info.pinIds},{"serialPorts",serial}}.dump();
        }catch(const std::exception& e){resp.ok=false;resp.error=std::string("inspectCheckedMcu failed: ")+e.what();}
        return resp;
    }
    if (msg.type == "getExecutionIdentity") {
        resp.ok = true;
        resp.payloadJson = nlohmann::json{{"sessionExecutionId",std::to_string(session.activeExecutionId())}}.dump();
        return resp;
    }
    if (msg.type == "getSimulationTime") {
        // Achado de auditoria de UI 2026-07-09 (paridade SimulIDE: `InfoWidget::setRate()` mostra a
        // taxa REAL alcançada, não uma configuração estática) -- `Scheduler::nowNs()` já existe e é
        // exatamente o que falta pra Extension calcular `Δ(tempo simulado)/Δ(tempo de parede)` entre
        // duas amostras (mesma técnica do SimulIDE real: tempo simulado dividido pelo tempo de
        // parede decorrido). Verbo somente-leitura, sem estado novo no Core.
        //
        // Achado 2026-07-22 (usuário: LED de 500ms via millis() demora ~4s reais mesmo com a
        // simulação "a 100%"): `scheduler().nowNs()` é o relógio do solver ELÉTRICO, propositalmente
        // pareado a 1:1 com o relógio de parede (ver Scheduler::start()) -- não tem relação nenhuma
        // com o progresso real do MCU/QEMU. `mcuVirtualNs` (quando há MCU na sessão) é o relógio que
        // `millis()`/FreeRTOS tick REALMENTE leem -- incluído aqui pra Extension calcular um segundo
        // indicador honesto ("MCU real-time ratio"), sem substituir o indicador elétrico existente.
        nlohmann::json payload{{"simulatedNs", session.scheduler().nowNs()}};
        if (const auto mcuVirtualNs = session.firstMcuVirtualTimeNs()) payload["mcuVirtualNs"] = *mcuVirtualNs;
        resp.ok = true;
        resp.payloadJson = payload.dump();
        return resp;
    }

    // ── esquemático: componentes e fios ───────────────────────────────────────
    // PLC IEC 61131-3: artifact/interface, bindings and watch/force/reset. The native module is
    // always spawned by PlcRuntime; this IPC surface never loads it into the Core process.
    if (msg.type == "setPythonExecutable") {
        try {
            const auto payload = nlohmann::json::parse(msg.payloadJson.empty() ? "{}" : msg.payloadJson);
            session.setPythonExecutable(payload.at("executable").get<std::string>());
            resp.ok = true;
        } catch (const std::exception& error) { resp.ok = false; resp.error = error.what(); }
        return resp;
    }
    if (msg.type == "setPythonStepTimeout") {
        try {
            const auto payload = nlohmann::json::parse(msg.payloadJson.empty() ? "{}" : msg.payloadJson);
            const int64_t timeoutMs = payload.at("timeoutMs").get<int64_t>();
            if (timeoutMs < 10 || timeoutMs > 60'000) throw std::out_of_range("timeoutMs deve estar entre 10 e 60000");
            session.setPythonStepTimeoutMs(static_cast<uint32_t>(timeoutMs));
            resp.ok = true;
        } catch (const std::exception& error) { resp.ok = false; resp.error = error.what(); }
        return resp;
    }
    if (msg.type == "loadPlcArtifact") {
        try {
            const auto payload = nlohmann::json::parse(msg.payloadJson.empty() ? "{}" : msg.payloadJson);
            const uint32_t instanceId = static_cast<uint32_t>(std::stoul(payload.value("instanceId", std::string{"0"})));
            if (!payload.contains("module") || payload["module"].is_null()) session.loadPlcArtifact(instanceId, std::nullopt);
            else session.loadPlcArtifact(instanceId, plcModuleFromJson(payload["module"]));
            resp.ok = true;
        } catch (const std::exception& error) { resp.ok = false; resp.error = error.what(); }
        return resp;
    }
    if (msg.type == "setPlcIoBindings") {
        try {
            const auto payload = nlohmann::json::parse(msg.payloadJson.empty() ? "{}" : msg.payloadJson);
            const uint32_t instanceId = static_cast<uint32_t>(std::stoul(payload.value("instanceId", std::string{"0"})));
            std::vector<simulation::PlcIoBindingRequest> bindings;
            for (const auto& item : payload.value("bindings", nlohmann::json::array())) {
                bindings.push_back({item.value("ioId", std::string{}), item.value("signalBlockId", std::string{})});
            }
            session.setPlcIoBindings(instanceId, std::move(bindings));
            resp.ok = true;
        } catch (const std::exception& error) { resp.ok = false; resp.error = error.what(); }
        return resp;
    }
    if (msg.type == "setPlcTaskInterval") {
        try {
            const auto payload = nlohmann::json::parse(msg.payloadJson.empty() ? "{}" : msg.payloadJson);
            const uint32_t instanceId = static_cast<uint32_t>(std::stoul(payload.value("instanceId", std::string{"0"})));
            session.setPlcTaskIntervalNs(instanceId, payload.at("intervalNs").get<uint64_t>());
            resp.ok = true;
        } catch (const std::exception& error) { resp.ok = false; resp.error = error.what(); }
        return resp;
    }
    if (msg.type == "plcGet" || msg.type == "plcSet" || msg.type == "plcForce" || msg.type == "plcUnforce") {
        try {
            const auto payload = nlohmann::json::parse(msg.payloadJson.empty() ? "{}" : msg.payloadJson);
            const uint32_t instanceId = static_cast<uint32_t>(std::stoul(payload.value("instanceId", std::string{"0"})));
            const std::string name = payload.at("qualifiedName").get<std::string>();
            std::string value;
            if (msg.type == "plcGet") value = session.plcGetVariable(instanceId, name);
            else if (msg.type == "plcSet") value = session.plcSetVariable(instanceId, name, payload.at("value").get<std::string>());
            else if (msg.type == "plcForce") value = session.plcForceVariable(instanceId, name, payload.at("value").get<std::string>());
            else value = session.plcUnforceVariable(instanceId, name);
            resp.ok = true;
            resp.payloadJson = nlohmann::json{{"value", value}}.dump();
        } catch (const std::exception& error) { resp.ok = false; resp.error = error.what(); }
        return resp;
    }
    if (msg.type == "plcReset" || msg.type == "plcWarmReset") {
        try {
            const auto payload = nlohmann::json::parse(msg.payloadJson.empty() ? "{}" : msg.payloadJson);
            const uint32_t instanceId = static_cast<uint32_t>(std::stoul(payload.value("instanceId", std::string{"0"})));
            if (msg.type == "plcWarmReset") session.plcWarmReset(instanceId);
            else session.plcReset(instanceId);
            resp.ok = true;
        } catch (const std::exception& error) { resp.ok = false; resp.error = error.what(); }
        return resp;
    }

    if (msg.type == "addComponent") {
        try {
            const nlohmann::json payload =
                msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            ComponentParams params;
            if(payload.contains("checkedMcu")){
                if(payload.value("typeId",std::string{})!="mcu.checked")throw std::invalid_argument("checkedMcu requires typeId mcu.checked");
                const auto& checked=payload.at("checkedMcu");
                if(!checked.is_object())throw std::invalid_argument("checkedMcu must be an object");
                for(const auto& item:checked.items())if(item.key()!="profile" && item.key()!="chipDescriptor")throw std::invalid_argument("unknown checkedMcu creation field");
                params.checkedMcuProfile=checked.at("profile").get<std::string>();
                params.checkedChipDescriptor=checked.at("chipDescriptor").get<std::string>();
            }
            params.instanceName = payload.value("instanceName", std::string{});
            if (payload.contains("signalAliases") && payload["signalAliases"].is_array())
                for (const auto& alias : payload["signalAliases"]) if (alias.is_string()) params.signalAliases.push_back(alias.get<std::string>());
            if (payload.contains("properties") && payload["properties"].is_object()) {
                for (const auto& [key, value] : payload["properties"].items()) {
                    params.properties[key] = jsonToPropertyValue(value);
                }
            }
            // IDs/posições de pino vindos da Webview — built-ins ignoram o id daqui (usam um
            // hardcoded na própria factory, ver registerBuiltinComponents) e só leem a posição,
            // mas plugins (NativeDeviceProxy) usam ESTES ids diretamente como ComponentMeta::pins
            // — sem isso, connectWire nunca acertaria o pino certo de um plugin (ver
            // .spec/archive/legacy-v2/lasecsimul.spec sobre instrumentos/plugins ABI).
            if (payload.contains("pins") && payload["pins"].is_array()) {
                for (const auto& pinJson : payload["pins"]) {
                    Pin pin;
                    pin.id = pinJson.value("id", std::string{});
                    pin.x = pinJson.value("x", 0.0);
                    pin.y = pinJson.value("y", 0.0);
                    params.pinList.push_back(std::move(pin));
                }
            }
            // Chave irmã "fpga" (não dentro de "properties" -- PropertyValue é só escalar, ver
            // ComponentParams.hpp) -- mesma forma que o componente salvo no .lsproj usa (plano
            // FPGA, seção "Property/config storage"), só pra `digital.generic_fpga`.
            if (payload.contains("fpga") && payload["fpga"].is_object()) {
                const nlohmann::json& fpgaJson = payload["fpga"];
                if (fpgaJson.contains("sources") && fpgaJson["sources"].is_array()) {
                    for (const auto& source : fpgaJson["sources"]) {
                        if (source.is_string()) params.fpgaSources.push_back(source.get<std::string>());
                    }
                }
                params.fpgaTop = fpgaJson.value("top", std::string{});
                params.fpgaStandard = fpgaJson.value("standard", std::string{"08"});
                if (fpgaJson.contains("ports") && fpgaJson["ports"].is_array()) {
                    for (const auto& portJson : fpgaJson["ports"]) {
                        fpga::PortSpec spec;
                        spec.name = portJson.value("name", std::string{});
                        spec.isInput = portJson.value("direction", std::string{"in"}) == "in";
                        spec.width = portJson.value("width", 1u);
                        spec.downto = portJson.value("downto", true);
                        if (portJson.contains("leftIndex")) spec.leftIndex = portJson["leftIndex"].get<int32_t>();
                        if (portJson.contains("rightIndex")) spec.rightIndex = portJson["rightIndex"].get<int32_t>();
                        if (!spec.name.empty()) params.fpgaPorts.push_back(std::move(spec));
                    }
                }
                // Toolchain resolvido pela Extension (setting `lasecsimul.fpga.ghdlPath`, caminho do
                // módulo VPI empacotado, `.lasecsimul/fpga-cache/` do projeto -- ver Step 8) e enviado
                // FRESCO a cada `addComponent`, nunca guardado/cacheado a nível de sessão: mesma
                // disciplina de `qemuBinaryOverride` em `loadMcuFirmware` abaixo. Isso é o que permite
                // a factory de `digital.generic_fpga` (registerBuiltinComponents) construir um
                // `GhdlBackend` já configurado SEM precisar de nenhum estado mutável de sessão nem
                // depender de ordem entre registro de tipo e chegada de config por IPC.
                params.fpgaGhdlBinary = fpgaJson.value("ghdlBinary", std::string{"ghdl"});
                params.fpgaVpiModulePath = fpgaJson.value("vpiModulePath", std::string{});
                params.fpgaCacheRootDir = fpgaJson.value("cacheRootDir", std::string{});
                params.fpgaSourceRootDir = fpgaJson.value("sourceRootDir", std::string{});
            }
            const std::string typeId = payload.value("typeId", std::string{});
            if (session.isSubcircuitType(typeId)) {
                // Subcircuito: nem `properties`/`pins` do payload se aplicam (interno já vem fixo
                // do .lssubcircuit) — ver .spec/archive/legacy-v2/lasecsimul-subcircuits.spec, seção 5.1/6.
                const session::SubcircuitExpansionResult expansion = session.addSubcircuitInstance(typeId);
                nlohmann::json exposedPinsJson = nlohmann::json::object();
                for (const auto& [pinId, exposed] : expansion.exposedPins) {
                    exposedPinsJson[pinId] = {{"instanceId", std::to_string(exposed.instanceId)}, {"pinId", exposed.pinId}};
                }
                // Fronteira Signal Graph -- SEMPRE uma chave separada de "exposedPins" (nunca
                // fundidas no mesmo objeto JSON), mesma separação de domínio de
                // `SubcircuitExpansionResult::exposedSignalPins`. A Extension é livre pra fundir os
                // dois num único cache de RESOLUÇÃO de fio (`resolveWireEndpoint`) porque ali não é
                // uma decisão semântica, só "ache o {instanceId,pinId} real" -- mas o contrato de
                // IPC em si preserva a separação.
                nlohmann::json exposedSignalPinsJson = nlohmann::json::object();
                for (const auto& [pinId, exposed] : expansion.exposedSignalPins) {
                    exposedSignalPinsJson[pinId] = {{"instanceId", std::to_string(exposed.instanceId)}, {"pinId", exposed.pinId}};
                }
                resp.ok = true;
                resp.payloadJson = nlohmann::json{{"instanceId", std::to_string(expansion.subcircuitInstanceId)},
                                                   {"exposedPins", exposedPinsJson},
                                                   {"exposedSignalPins", exposedSignalPinsJson},
                                                   {"topologyRevision", session.wireTopologyRevision()},
                                                   {"primaryMcuInstanceId",
                                                    expansion.primaryMcuInstanceId
                                                        ? nlohmann::json(std::to_string(*expansion.primaryMcuInstanceId))
                                                        : nlohmann::json(nullptr)}}
                                        .dump();
            } else {
                const uint32_t instanceId = session.addComponent(typeId, params);
                resp.ok = true;
                resp.payloadJson = nlohmann::json{{"instanceId", std::to_string(instanceId)},
                                                   {"topologyRevision", session.wireTopologyRevision()}}.dump();
            }
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("addComponent falhou: ") + e.what();
        }
        return resp;
    }
    if (msg.type == "setProperty") {
        try {
            const nlohmann::json payload =
                msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            const uint32_t instanceId = static_cast<uint32_t>(std::stoul(payload.value("instanceId", std::string{"0"})));
            const std::string name = payload.value("name", std::string{});
            const std::optional<PropertySchema> schema = session.propertySchemaOf(instanceId, name);
            uint64_t appliedAtNs = 0;
            const std::optional<std::string> error =
                session.setProperty(instanceId, name, jsonToPropertyValue(payload.at("value")), &appliedAtNs);

            if (error) {
                const ParsedPropertyError parsed = parsePropertyError(*error);
                resp.ok = false;
                resp.error = parsed.message;
                resp.payloadJson = nlohmann::json{{"errorCode", parsed.code}}.dump();
            } else {
                resp.ok = true;
                // `appliedAtNs`: tempo simulado em que o Core aplicou o valor (ADR 0012) -- o mesmo
                // instante do evento `parameter` das séries assinadas.
                nlohmann::json result{{"appliedAtNs", appliedAtNs}};
                if (schema && (schema->flags & PropertySchemaRequiresRestart) != 0) result["requiresRestart"] = true;
                resp.payloadJson = result.dump();
            }
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("setProperty falhou: ") + e.what();
        }
        return resp;
    }
    if (msg.type == "getPerformanceMetrics") {
        const session::SimulationPerformanceSnapshot core = session.performanceMetrics();
        const trace::Recorder& traceRecorder = trace::Recorder::instance();
        const char* traceMode = traceRecorder.mode() == trace::Mode::Detailed ? "detailed"
            : traceRecorder.mode() == trace::Mode::Counters ? "counters" : "off";
        const ipc::IpcServer::MetricsSnapshot ipcMetrics = server.metrics();
        const std::shared_ptr<const simulation::SimulationPlan> plan = session.simulationPlan();
        const python::PythonRuntimeMetrics& pythonMetrics = session.pythonRuntime().metrics();
        const python::PythonEnvironmentDiagnostics& pythonEnvironment = session.pythonRuntime().environment();
        const char* pythonHealth = session.pythonRuntime().health() == python::PythonWorkerHealth::Ready ? "ready"
            : session.pythonRuntime().health() == python::PythonWorkerHealth::Faulted ? "faulted" : "stopped";
        resp.ok = true;
        resp.payloadJson = nlohmann::json{
            {"enabled", core.enabled}, {"simulatedNanoseconds", core.simulatedNanoseconds},
            {"eventsProcessed", core.eventsProcessed}, {"timeSteps", core.timeSteps},
            {"settleIterations", core.settleIterations}, {"settleNanoseconds", core.settleNanoseconds},
            {"componentStamps", core.componentStamps}, {"deviceStampNanoseconds", core.deviceStampNanoseconds},
            {"solverCalls", core.solverCalls}, {"solverNanoseconds", core.solverNanoseconds},
            {"topologyRebuilds", core.topologyRebuilds}, {"topologyNanoseconds", core.topologyNanoseconds},
            {"pendingEvents", core.pendingEvents}, {"acceptedTransientSteps", core.acceptedTransientSteps},
            {"rejectedTransientSteps", core.rejectedTransientSteps},
            {"acceptedSignalDynamicSteps", core.acceptedSignalDynamicSteps},
            {"rejectedSignalDynamicSteps", core.rejectedSignalDynamicSteps},
            {"signalDiscontinuityEvents", core.signalDiscontinuityEvents},
            {"signalLastStepNs", core.signalLastStepNs},
            {"signalLastErrorRatio", core.signalLastErrorRatio}, {"solverThreads", core.solverThreads},
            {"solverWorkerThreads", core.solverWorkerThreads},
            {"solverMaxParallelTasks", core.solverMaxParallelTasks},
            {"maxSettleNanoseconds", core.maxSettleNanoseconds},
            {"maxSettleAtNowNs", core.maxSettleAtNowNs},
            {"advanceLimitWaitCount", core.advanceLimitWaitCount},
            {"advanceLimitWaitNanoseconds", core.advanceLimitWaitNanoseconds},
            {"pacingSleepNanoseconds", core.pacingSleepNanoseconds},
            {"lockstepIdleWaitNanoseconds", core.lockstepIdleWaitNanoseconds},
            {"causalTrace", nlohmann::json{
                {"mode", traceMode},
                {"capacity", traceRecorder.capacity()},
                {"written", traceRecorder.written()},
                {"dropped", traceRecorder.dropped()},
                {"highWatermark", traceRecorder.highWatermark()},
                {"i2cEnter", traceRecorder.eventCount(trace::EventType::I2cEnter)},
                {"i2cHandled", traceRecorder.eventCount(trace::EventType::I2cHandled)},
            }},
            {"simulationPlan", plan ? nlohmann::json{
                {"generation", plan->generation},
                {"runtimeGeneration", session.runtimeState().planGeneration},
                {"authoringRevision", plan->authoringRevision},
                {"normalizedAuthoringHash", plan->normalizedAuthoringHash},
                {"pendingDomains", static_cast<uint32_t>(session.pendingPlanDomains())},
                {"activeComponents", plan->execution->activeComponents.size()},
                {"reactiveComponents", plan->execution->reactiveComponents.size()},
                {"fpgaComponents", plan->execution->fpgaComponents.size()},
                {"mcuComponents", plan->execution->mcuComponents.size()},
                {"pythonBlocks", plan->python ? plan->python->blocks.size() : 0},
                {"electricalGroups", plan->electrical->groups.size()},
                {"electricalNodes", plan->electrical->listenersByNode.size()}}
                : nlohmann::json(nullptr)},
            {"resourceBudget", nlohmann::json{
                {"maxWorkerThreads", session.resourceGovernor().budget().maxWorkerThreads},
                {"maxParallelTasks", session.resourceGovernor().budget().maxParallelTasks},
                {"maxExternalProcesses", session.resourceGovernor().budget().maxExternalProcesses},
                {"maxBuildJobs", session.resourceGovernor().budget().maxBuildJobs},
                {"telemetryQueueBytes", session.resourceGovernor().budget().telemetryQueueBytes},
                {"commandQueueCapacity", session.resourceGovernor().budget().commandQueueCapacity}}},
            {"python", nlohmann::json{
                {"health", pythonHealth}, {"workerRunning", session.pythonRuntime().workerRunning()},
                {"workerProcessId", session.pythonRuntime().workerProcessId()},
                {"fault", session.pythonRuntime().faultMessage()},
                {"workerStarts", pythonMetrics.workerStarts}, {"batches", pythonMetrics.batches},
                {"steps", pythonMetrics.steps}, {"requestBytes", pythonMetrics.requestBytes},
                {"responseBytes", pythonMetrics.responseBytes}, {"timeouts", pythonMetrics.timeouts},
                {"crashes", pythonMetrics.crashes}, {"restarts", pythonMetrics.restarts},
                {"environment", nlohmann::json{{"implementation", pythonEnvironment.implementation},
                    {"version", pythonEnvironment.version}, {"executable", pythonEnvironment.executable},
                    {"platform", pythonEnvironment.platform}, {"dependencies", pythonEnvironment.dependencies}}}}},
            {"ipc", nlohmann::json{{"requests", ipcMetrics.requests}, {"notifications", ipcMetrics.notifications},
                                   {"receivedBytes", ipcMetrics.receivedBytes}, {"sentBytes", ipcMetrics.sentBytes},
                                   {"parseNanoseconds", ipcMetrics.parseNanoseconds},
                                   {"handlerNanoseconds", ipcMetrics.handlerNanoseconds},
                                   {"serializationNanoseconds", ipcMetrics.serializationNanoseconds},
                                   {"notificationQueueDepth", ipcMetrics.notificationQueueDepth},
                                   {"maxNotificationQueueDepth", ipcMetrics.maxNotificationQueueDepth},
                                   {"notificationQueueBytes", ipcMetrics.notificationQueueBytes},
                                   {"rejectedNotifications", ipcMetrics.rejectedNotifications},
                                   {"controlQueueDepth", ipcMetrics.controlQueueDepth},
                                   {"telemetryQueueDepth", ipcMetrics.telemetryQueueDepth},
                                   {"coalescedTelemetryFrames", ipcMetrics.coalescedTelemetryFrames},
                                   {"coalescedTelemetryBytes", ipcMetrics.coalescedTelemetryBytes},
                                   {"droppedTelemetryFrames", ipcMetrics.droppedTelemetryFrames},
                                   {"droppedTelemetryBytes", ipcMetrics.droppedTelemetryBytes},
                                   {"rejectedControlNotifications", ipcMetrics.rejectedControlNotifications},
                                   {"notificationWorkerStarted", ipcMetrics.notificationWorkerStarted}}}
        }.dump();
        return resp;
    }
    if (msg.type == "resetPerformanceMetrics") {
        session.resetPerformanceMetrics();
        server.resetMetrics();
        resp.ok = true;
        return resp;
    }
    if (msg.type == "getProperty") {
        try {
            const nlohmann::json payload =
                msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            const uint32_t instanceId = static_cast<uint32_t>(std::stoul(payload.value("instanceId", std::string{"0"})));
            const std::string name = payload.value("name", std::string{});
            // [FIX] getProperty IPC head-of-line blocking (2026-08-28) -- tryPropertyValueOf()
            // (trySynchronized(), never blocks the serial IPC dispatch thread on
            // Scheduler::m_mutex) instead of the blocking propertyValueOf(). Outer nullopt =
            // Scheduler busy (distinct "busy" errorCode -- must never be conflated with
            // "unknown_property", a different, non-transient condition); outer present + inner
            // nullopt = component/property genuinely not found; outer present + inner value =
            // success. See SimulationSession::tryPropertyValueOf() doc-comment.
            const std::optional<std::optional<PropertyValue>> outer = session.tryPropertyValueOf(instanceId, name);
            if (!outer) {
                resp.ok = false;
                resp.error = "simulacao ocupada; propriedade adiada";
                resp.payloadJson = nlohmann::json{{"errorCode", "busy"}}.dump();
            } else if (!*outer) {
                resp.ok = false;
                resp.error = "propriedade desconhecida: " + name;
                resp.payloadJson = nlohmann::json{{"errorCode", "unknown_property"}}.dump();
            } else {
                resp.ok = true;
                resp.payloadJson = nlohmann::json{{"value", propertyValueToJson(**outer)}}.dump();
            }
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("getProperty falhou: ") + e.what();
        }
        return resp;
    }
    if (msg.type == "drainUart") {
        try {
            const nlohmann::json payload = nlohmann::json::parse(msg.payloadJson.empty() ? "{}" : msg.payloadJson);
            const uint32_t instanceId = static_cast<uint32_t>(std::stoul(payload.value("instanceId", std::string{"0"})));
            // `tryDrainUartRx` (bug real de performance corrigido 2026-07-18: 3 chamadas BLOQUEANTES
            // de propertyValueOf aqui travavam a thread de IPC inteira sempre que coincidiam com um
            // ciclo de settle do Scheduler em andamento -- ver o doc-comment dela em
            // SimulationSession.hpp) -- 1 aquisição de mutex NÃO BLOQUEANTE em vez de 3 bloqueantes.
            // "simulacao ocupada" aqui é esperado e frequente (não um erro de verdade): o chamador
            // (LasecPlotBroker::poll, a cada 10-50ms) já trata qualquer falha de leitura como "sem
            // dado novo desta vez, tenta de novo no próximo poll" -- nenhum byte se perde, o buffer
            // RX real só é drenado quando esta chamada de fato consegue o snapshot.
            // errorCode="busy" (mesmo contrato do getProperty/getUartStatus): sem ele a Extension
            // não distinguia "ocupado, tenta no próximo poll" de falha real e o Serial Terminal
            // exibia (e reabria) a janela com o aviso a cada poll de 10 ms.
            const auto snapshot = session.tryDrainUartRx(instanceId);
            if (!snapshot) {
                resp.ok = false;
                resp.error = "drainUart falhou: simulacao ocupada; telemetria adiada";
                resp.payloadJson = nlohmann::json{{"errorCode", "busy"}}.dump();
                return resp;
            }
            resp.ok = true;
            resp.payloadJson = nlohmann::json{
                {"dataHex", snapshot->dataHex},
                {"simulationTimeNs", session.scheduler().nowNs()},
                {"pending", snapshot->pending},
                {"dropped", snapshot->dropped},
            }.dump();
        } catch (const std::exception& e) { resp.ok = false; resp.error = std::string("drainUart falhou: ") + e.what(); }
        return resp;
    }
    if (msg.type == "writeUart") {
        try {
            const nlohmann::json payload = nlohmann::json::parse(msg.payloadJson.empty() ? "{}" : msg.payloadJson);
            const uint32_t instanceId = static_cast<uint32_t>(std::stoul(payload.value("instanceId", std::string{"0"})));
            const std::string dataHex = payload.value("dataHex", std::string{});
            if ((dataHex.size() & 1u) != 0 || dataHex.size() > 8192u || !std::all_of(dataHex.begin(), dataHex.end(), [](unsigned char c) { return std::isxdigit(c) != 0; }))
                throw std::invalid_argument("dataHex UART inválido ou maior que 4096 bytes");
            if (const auto error = session.setProperty(instanceId, "uart_tx_hex", PropertyValue{dataHex})) throw std::runtime_error(*error);
            // [FIX] writeUart serial-IPC head-of-line blocking (2026-08-28) -- the write itself
            // (setProperty above) is already committed by this point; these two reads are pure
            // telemetry attached to the response, never gating the write's own success/failure.
            // tryPropertyValueOf() instead of the blocking propertyValueOf(): busy, not-found, and
            // wrong-type all collapse to the same 0.0 fallback the not-found case already used --
            // resp.ok stays true regardless, so a transiently busy Scheduler can never masquerade
            // as a write failure (which would risk a client retry duplicating the TX).
            const auto pending = session.tryPropertyValueOf(instanceId, "uart_tx_pending");
            const auto dropped = session.tryPropertyValueOf(instanceId, "uart_tx_dropped");
            resp.ok = true;
            resp.payloadJson = nlohmann::json{
                {"pending", pending && *pending && std::holds_alternative<double>(**pending) ? std::get<double>(**pending) : 0.0},
                {"dropped", dropped && *dropped && std::holds_alternative<double>(**dropped) ? std::get<double>(**dropped) : 0.0},
                {"simulationTimeNs", session.scheduler().nowNs()},
            }.dump();
        } catch (const std::exception& e) { resp.ok = false; resp.error = std::string("writeUart falhou: ") + e.what(); }
        return resp;
    }
    if (msg.type == "getUartStatus") {
        try {
            const nlohmann::json payload = nlohmann::json::parse(msg.payloadJson.empty() ? "{}" : msg.payloadJson);
            const uint32_t instanceId = static_cast<uint32_t>(std::stoul(payload.value("instanceId", std::string{"0"})));
            // [FIX] getUartStatus serial-IPC head-of-line blocking (2026-08-28) -- pure read, no
            // side effect to protect (unlike writeUart above). pending is load-bearing for
            // CoreUartTransport's flow control (chunk sizing), so busy must be reported explicitly
            // (errorCode="busy", same contract getProperty already uses) rather than silently
            // defaulted to 0 -- a stale "0 pending" would make the client think the full buffer is
            // free and risk oversending/avoidable drops.
            const auto pending = session.tryPropertyValueOf(instanceId, "uart_tx_pending");
            if (!pending) {
                resp.ok = false;
                resp.error = "simulacao ocupada; status UART adiado";
                resp.payloadJson = nlohmann::json{{"errorCode", "busy"}}.dump();
                return resp;
            }
            const auto dropped = session.tryPropertyValueOf(instanceId, "uart_tx_dropped");
            if (!dropped) {
                resp.ok = false;
                resp.error = "simulacao ocupada; status UART adiado";
                resp.payloadJson = nlohmann::json{{"errorCode", "busy"}}.dump();
                return resp;
            }
            resp.ok = true;
            resp.payloadJson = nlohmann::json{
                {"pending", *pending && std::holds_alternative<double>(**pending) ? std::get<double>(**pending) : 0.0},
                {"dropped", *dropped && std::holds_alternative<double>(**dropped) ? std::get<double>(**dropped) : 0.0},
            }.dump();
        } catch (const std::exception& e) { resp.ok = false; resp.error = std::string("getUartStatus falhou: ") + e.what(); }
        return resp;
    }
    if (msg.type == "hartTransact") {
        try {
            const nlohmann::json payload = nlohmann::json::parse(msg.payloadJson.empty() ? "{}" : msg.payloadJson);
            const uint32_t instanceId = static_cast<uint32_t>(std::stoul(payload.value("instanceId", std::string{"0"})));
            const std::string hex = payload.value("frameHex", std::string{});
            if (hex.empty() || (hex.size() & 1u) != 0 || hex.size() > 544u ||
                !std::all_of(hex.begin(), hex.end(), [](unsigned char c) { return std::isxdigit(c) != 0; }))
                throw std::invalid_argument("frameHex HART invalido ou maior que 272 bytes");
            std::vector<uint8_t> frame; frame.reserve(hex.size() / 2);
            for (size_t i = 0; i < hex.size(); i += 2) frame.push_back(static_cast<uint8_t>(std::stoul(hex.substr(i, 2), nullptr, 16)));
            const auto result = session.hartTransact(instanceId, frame);
            if (!result) throw std::runtime_error("transacao HART rejeitada: componente desabilitado, invalido ou quadro incorreto");
            static constexpr char digits[] = "0123456789abcdef";
            std::string out; out.reserve(result->size() * 2);
            for (uint8_t b : *result) { out.push_back(digits[b >> 4]); out.push_back(digits[b & 15]); }
            resp.ok = true; resp.payloadJson = nlohmann::json{{"frameHex", out}, {"simulationTimeNs", session.scheduler().nowNs()}}.dump();
        } catch (const std::exception& e) { resp.ok = false; resp.error = std::string("hartTransact falhou: ") + e.what(); }
        return resp;
    }
    if (msg.type == "setModelWorkspace") {
        // Model Workspace do projeto (docs/66 §3): `{variables:[{name, value}]}` em ordem de avaliação.
        try {
            const nlohmann::json payload =
                msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            std::vector<session::SimulationSession::ModelVariable> variables;
            for (const auto& entry : payload.value("variables", nlohmann::json::array()))
                variables.push_back({entry.value("name", std::string{}), entry.value("value", std::string{})});
            nlohmann::json errors = nlohmann::json::array();
            for (const auto& [name, message] : session.setModelWorkspace(variables))
                errors.push_back({{"name", name}, {"message", message}});
            resp.ok = true;
            resp.payloadJson = nlohmann::json{{"errors", errors}}.dump();
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("setModelWorkspace falhou: ") + e.what();
        }
        return resp;
    }
    if (msg.type == "setSubcircuitChildProperty") {
        // Overlay de Modo Placa no circuito principal -- edita uma propriedade de um componente
        // DENTRO de um subcircuito (ex: "button_en") endereçando por id local em vez do índice Core
        // (que a Extension não conhece pra filhos de subcircuito, só pra instâncias de topo, ver
        // `coreInstanceIdByComponentId` em extension.ts). Mesmo formato de resposta de "setProperty".
        try {
            const nlohmann::json payload =
                msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            const uint32_t outerInstanceId = static_cast<uint32_t>(std::stoul(payload.value("instanceId", std::string{"0"})));
            const std::string localId = payload.value("localId", std::string{});
            const std::string name = payload.value("name", std::string{});
            // Busca do filho + escrita numa só passagem pela fila de comandos (como "setProperty"):
            // com a simulação rodando a edição espera o passo em vez de falhar com "ocupada".
            uint64_t appliedAtNs = 0;
            const std::optional<std::string> error =
                session.setSubcircuitChildProperty(outerInstanceId, localId, name, jsonToPropertyValue(payload.at("value")), &appliedAtNs);
            if (error) {
                const ParsedPropertyError parsed = parsePropertyError(*error);
                resp.ok = false;
                resp.error = parsed.code == "child_not_found"
                    ? "setSubcircuitChildProperty: componente interno '" + localId + "' não encontrado"
                    : parsed.message;
                resp.payloadJson = nlohmann::json{{"errorCode", parsed.code}}.dump();
            } else {
                resp.ok = true;
                resp.payloadJson = nlohmann::json{{"appliedAtNs", appliedAtNs}}.dump();
            }
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("setSubcircuitChildProperty falhou: ") + e.what();
        }
        return resp;
    }
    if (msg.type == "getSubcircuitChildInstanceId") {
        try {
            const nlohmann::json payload =
                msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            const uint32_t outerInstanceId = static_cast<uint32_t>(std::stoul(payload.value("instanceId", std::string{"0"})));
            const std::string localId = payload.value("localId", std::string{});
            const std::optional<uint32_t> childIndex = session.findSubcircuitChildByLocalId(outerInstanceId, localId);
            if (!childIndex) {
                resp.ok = false;
                resp.error = "getSubcircuitChildInstanceId: componente interno '" + localId + "' não encontrado";
                return resp;
            }
            resp.ok = true;
            resp.payloadJson = nlohmann::json{{"instanceId", std::to_string(*childIndex)}}.dump();
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("getSubcircuitChildInstanceId falhou: ") + e.what();
        }
        return resp;
    }
    // Renomeia um túnel e atualiza a topologia do Netlist (grupo de túnel). Não pode passar pelo
    // caminho genérico de setProperty (que só re-stampa sem rebuildar topologia). Ver Tunnel.hpp e
    // SimulationSession::setTunnelName. Payload: { instanceId, pinId, oldName, newName }.
    if (msg.type == "setTunnelName") {
        try {
            const nlohmann::json payload =
                msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            const uint32_t instanceId = static_cast<uint32_t>(std::stoul(payload.value("instanceId", std::string{"0"})));
            const std::string pinId = payload.value("pinId", std::string{});
            const std::string oldName = payload.value("oldName", std::string{});
            const std::string newName = payload.value("newName", std::string{});
            session.setTunnelName(instanceId, pinId, oldName, newName);
            resp.ok = true;
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("setTunnelName falhou: ") + e.what();
        }
        return resp;
    }
    if (msg.type == "removeComponent") {
        try {
            const nlohmann::json payload =
                msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            const uint32_t instanceId = static_cast<uint32_t>(std::stoul(payload.value("instanceId", std::string{"0"})));
            if (session.isSubcircuitInstance(instanceId)) {
                session.removeSubcircuitInstance(instanceId); // cascata -- seção 5.4
            } else {
                session.removeComponent(instanceId);
            }
            resp.ok = true;
            resp.payloadJson = nlohmann::json{{"topologyRevision", session.wireTopologyRevision()}}.dump();
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("removeComponent falhou: ") + e.what();
        }
        return resp;
    }
    // Leitura genérica do estado opaco de QUALQUER instância (built-in ou plugin) — mecanismo único
    // de "ler de volta" um valor calculado, em vez de um verbo por tipo de componente (ver
    // .spec/archive/legacy-v2/lasecsimul.spec sobre instrumentos como plugin ABI). Quem decide o que os bytes
    // significam é o chamador (ex: a Extension sabe que "instruments.voltmeter" devolve 8 bytes =
    // 1 double). Mesma ressalva de concorrência que já existe hoje para addComponent/setProperty/
    // connectWire/removeComponent enquanto a simulação está rodando: lido na thread de IPC enquanto
    // o Scheduler pode estar mutando o mesmo IComponentModel na thread dele, sem mutex entre as
    // duas — não introduzido por este handler, ver docs/mvp-limitacoes.md.
    if (msg.type == "subscribeInstrumentHistory" || msg.type == "acknowledgeInstrumentHistory" ||
        msg.type == "unsubscribeInstrumentHistory") {
        try {
            const auto payload=nlohmann::json::parse(msg.payloadJson);
            nlohmann::json result;
            if (msg.type == "subscribeInstrumentHistory") {
                const auto id=static_cast<uint32_t>(std::stoul(payload.at("instanceId").get<std::string>()));
                result={{"subscriptionId",session.subscribeInstrumentHistory(id,payload.value("captureKey",std::string{}))}};
            } else if (msg.type == "unsubscribeInstrumentHistory" && payload.contains("captureKey")) {
                result={{"removed",session.unsubscribeInstrumentHistory(payload.at("captureKey").get<std::string>())}};
            } else {
                const auto id=payload.at("subscriptionId").get<uint32_t>();
                if (msg.type == "unsubscribeInstrumentHistory")
                    result={{"removed",session.unsubscribeInstrumentHistory(id)}};
                else result={{"accepted",session.acknowledgeInstrumentHistory(id,
                    payload.at("generation").get<uint64_t>(),payload.at("toSeq").get<uint64_t>())}};
            }
            resp.ok=true;resp.payloadJson=result.dump();
        } catch(const std::exception& error) {
            resp.ok=false;resp.error=msg.type+" falhou: "+error.what();
        }
        return resp;
    }
    if (msg.type == "getInstrumentHistory" || msg.type == "readInstrumentHistory") {
        try {
            auto payload=nlohmann::json::parse(msg.payloadJson);
            const bool capture=msg.type=="readInstrumentHistory";
            session::InstrumentCaptureView lease;
            session::InstrumentHistorySnapshot snapshot;
            bool captureReset=false;
            if(capture) {
                lease=session.getInstrumentCapture(payload.at("subscriptionId").get<uint32_t>());
                if(!lease.ready) {
                    resp.ok=true;resp.payloadJson=nlohmann::json{{"subscriptionId",lease.subscriptionId},
                        {"ready",false},{"closed",lease.closed},{"requiredUntilNs",lease.requiredUntilNs}}.dump();
                    return resp;
                }
                snapshot=*lease.snapshot;
                captureReset=!payload.contains("generation");
                if(!captureReset && payload.at("generation").get<uint64_t>()!=snapshot.stats.generation)
                    throw std::invalid_argument("geracao nao pertence a assinatura de historico");
                const auto cursor=payload.value("sinceSeq",lease.acknowledgedToSeq);
                if(cursor<lease.acknowledgedToSeq || cursor<lease.startSeq || cursor>lease.deliveredToSeq)
                    throw std::invalid_argument("cursor nao pertence ao prefixo entregue da assinatura");
                payload["generation"]=snapshot.stats.generation;
                payload["sinceSeq"]=cursor;payload["sealedOnly"]=true;
            } else {
                const auto id=static_cast<uint32_t>(std::stoul(payload.at("instanceId").get<std::string>()));
                snapshot=session.getInstrumentHistorySnapshot(id);
            }
            const auto& s=snapshot.stats;
            const bool same=payload.contains("generation") && payload.at("generation").get<uint64_t>()==s.generation;
            const bool sealedOnly=payload.value("sealedOnly",true);
            const uint64_t limit=sealedOnly?s.sealedToSeq:s.toSeq;
            const uint64_t requested=same?payload.value("sinceSeq",s.fromSeq):s.fromSeq;
            if(requested>limit) throw std::invalid_argument("cursor de historico avanca alem do prefixo disponivel");
            const uint64_t from=std::max(requested,s.fromSeq);
            const auto header=app::sliceInstrumentHistory(snapshot.state,s.vectorHistory,s.channels,0,0,s.bufferedSamples);
            const uint64_t budget=session.resourceGovernor().budget().telemetryQueueBytes;
            const uint64_t overhead=header.size()*2+2048;
            if(overhead>budget) throw std::runtime_error("cabecalho de historico excede ResourceBudget");
            const uint64_t rowBytes=s.bufferedSamples?(snapshot.state.size()-header.size())/s.bufferedSamples:0;
            const uint64_t budgetRows=rowBytes?(budget-overhead)/(rowBytes*2):16384;
            if(!budgetRows && limit>from) throw std::runtime_error("amostra de historico excede ResourceBudget");
            const uint64_t maximum=std::min(budgetRows,std::clamp<uint64_t>(payload.value("maxRows",uint64_t{16384}),1,16384));
            const uint64_t to=from+std::min(maximum,limit-from);
            const auto bytes=app::sliceInstrumentHistory(snapshot.state,s.vectorHistory,s.channels,
                static_cast<uint32_t>(from-s.fromSeq),static_cast<uint32_t>(to-from),s.bufferedSamples);
            static const char digits[]="0123456789abcdef";
            std::string hex;hex.reserve(bytes.size()*2);
            for(uint8_t byte:bytes) {hex.push_back(digits[byte>>4]);hex.push_back(digits[byte&15]);}
            auto result=nlohmann::json{{"stateHex",std::move(hex)},{"kind",s.vectorHistory?"vectorHistory":"channelHistory"},
                {"channels",s.channels},{"generation",s.generation},{"fromSeq",from},{"toSeq",to},
                {"sealedToSeq",s.sealedToSeq},{"availableToSeq",s.toSeq},{"reset",!same},
                {"lost",same && requested<s.fromSeq?s.fromSeq-requested:0},{"more",to<limit},
                {"totalRecorded",s.totalRecorded},{"overwritten",s.overwritten},{"cleared",s.cleared},
                {"clockRewinds",s.clockRewinds},{"explicitResets",s.explicitResets},
                {"sampleIntervalNs",s.sampleIntervalNs},{"oldestNs",s.oldestNs},{"latestNs",s.latestNs},
                {"bufferedSamples",s.bufferedSamples},{"sealedOnly",sealedOnly}};
            if(s.sampleRateHz)result["sampleRateHz"]=s.sampleRateHz;
            if(capture) {
                result["subscriptionId"]=lease.subscriptionId;result["ready"]=true;result["closed"]=lease.closed;
                result["reset"]=captureReset;result["requiredUntilNs"]=lease.requiredUntilNs;
            }
            auto encoded=ipc::JsonPayloadEncoder::encode(result);
            if(encoded.text().size()>session.resourceGovernor().budget().telemetryQueueBytes)
                throw std::runtime_error("historico serializado excede ResourceBudget");
            if(capture) session.noteInstrumentHistoryDelivered(lease.subscriptionId,s.generation,from,to);
            resp.ok=true;resp.encodedPayload=std::move(encoded);
        } catch(const std::exception& error) {
            resp.ok=false;resp.error=std::string("getInstrumentHistory falhou: ")+error.what();
        }
        return resp;
    }
    if (msg.type == "getComponentState") {
        try {
            const nlohmann::json payload =
                msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            const uint32_t instanceId = static_cast<uint32_t>(std::stoul(payload.value("instanceId", std::string{"0"})));
            std::vector<uint8_t> state = session.getComponentState(instanceId);
            // Janela expandida do Oscope por deltas: `history` = {kind:"channelHistory", channels, sinceNs}
            // devolve só as amostras novas (mesmo layout) e o maior timestamp do histórico inteiro.
            nlohmann::json extra = nlohmann::json::object();
            if (payload.contains("history") && payload.at("history").value("kind", std::string{}) == "channelHistory") {
                const nlohmann::json& history = payload.at("history");
                if (const auto filtered = app::filterChannelHistorySince(state, history.value("channels", uint32_t{0}),
                                                                          history.value("sinceNs", uint64_t{0}))) {
                    state = filtered->bytes;
                    extra = {{"filtered", true}, {"latestNs", filtered->latestNs}};
                }
            }
            static const char kHexDigits[] = "0123456789abcdef";
            std::string hex;
            hex.reserve(state.size() * 2);
            for (uint8_t byte : state) {
                hex.push_back(kHexDigits[(byte >> 4) & 0xF]);
                hex.push_back(kHexDigits[byte & 0xF]);
            }
            resp.ok = true;
            extra["stateHex"] = std::move(hex);
            resp.payloadJson = extra.dump();
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("getComponentState falhou: ") + e.what();
        }
        return resp;
    }
    // Saúde operacional (watchdog/CrashGuard) de uma instância -- visibilidade pra Extension
    // decidir se avisa o usuário (.spec/archive/legacy-v2/lasecsimul-native-devices.spec seção 13). Só leitura.
    if (msg.type == "getComponentStates") {
        try {
            const nlohmann::json payload = nlohmann::json::parse(msg.payloadJson);
            nlohmann::json states = nlohmann::json::object();
            nlohmann::json historyInfo = nlohmann::json::object();
            static const char digits[] = "0123456789abcdef";
            std::vector<std::string> keys;
            std::vector<uint32_t> ids;
            std::vector<uint32_t> historyChannels;
            std::vector<nlohmann::json> historyRequests;
            keys.reserve(payload.at("items").size());
            ids.reserve(payload.at("items").size());
            historyChannels.reserve(payload.at("items").size());
            historyRequests.reserve(payload.at("items").size());
            for (const auto& item : payload.at("items")) {
                keys.push_back(item.at("key").get<std::string>());
                ids.push_back(static_cast<uint32_t>(std::stoul(item.at("instanceId").get<std::string>())));
                const nlohmann::json history = item.value("history", nlohmann::json::object());
                const bool wantsChannelHistory = history.is_object() &&
                    history.value("kind", std::string{}) == "channelHistory";
                historyChannels.push_back(wantsChannelHistory
                    ? history.value("channels", uint32_t{0}) : uint32_t{0});
                historyRequests.push_back(wantsChannelHistory ? history : nlohmann::json::object());
            }
            std::vector<std::optional<ComponentTelemetryHistoryStats>> historyStats;
            const std::vector<std::vector<uint8_t>> batch = session.getComponentTelemetryStates(ids, historyChannels, &historyStats);
            for (size_t index = 0; index < batch.size(); ++index) {
                std::vector<uint8_t> bytes = batch[index];
                const auto& history = historyRequests[index];
                if (!history.empty()) {
                    if (const auto filtered = app::filterChannelHistorySince(
                            bytes, history.value("channels", uint32_t{0}),
                            history.value("sinceNs", uint64_t{0}))) {
                        bytes = filtered->bytes;
                        nlohmann::json info{{"filtered", true}, {"latestNs", filtered->latestNs}};
                        if (index < historyStats.size() && historyStats[index]) {
                            const ComponentTelemetryHistoryStats& stats = *historyStats[index];
                            info["totalRecorded"] = stats.totalRecorded;
                            info["overwritten"] = stats.overwritten;
                            info["cleared"] = stats.cleared;
                            info["clockRewinds"] = stats.clockRewinds;
                            info["explicitResets"] = stats.explicitResets;
                            info["sampleIntervalNs"] = stats.sampleIntervalNs;
                            info["oldestNs"] = stats.oldestNs;
                            info["bufferedSamples"] = stats.bufferedSamples;
                        }
                        historyInfo[keys[index]] = std::move(info);
                    }
                }
                std::string hex; hex.reserve(bytes.size() * 2);
                for (uint8_t byte : bytes) { hex.push_back(digits[byte >> 4]); hex.push_back(digits[byte & 15]); }
                states[keys[index]] = std::move(hex);
            }
            resp.ok = true;
            nlohmann::json result{{"states", states}};
            if (!historyInfo.empty()) result["history"] = std::move(historyInfo);
            resp.payloadJson = result.dump();
        } catch (const std::exception& e) {
            resp.ok = false; resp.error = std::string("getComponentStates falhou: ") + e.what();
        }
        return resp;
    }
    if (msg.type == "subscribeSeries") {
        // Séries gravadas no Core (ADR 0012). `channels[].instanceId` é o índice Core do componente
        // (para filhos de subcircuito, o de `getSubcircuitChildInstanceId`).
        try {
            const nlohmann::json payload = nlohmann::json::parse(msg.payloadJson.empty() ? "{}" : msg.payloadJson);
            simulation::SeriesSubscriptionRequest request;
            request.periodNs = payload.value("periodNs", uint64_t{0});
            request.capacityRows = payload.value("capacityRows", uint32_t{65536});
            request.lossless = payload.value("lossless",false);
            for (const auto& channel : payload.at("channels")) {
                simulation::SeriesChannelRequest parsed;
                parsed.componentIndex = static_cast<uint32_t>(std::stoul(channel.at("instanceId").get<std::string>()));
                parsed.port = channel.value("port", std::string{"out"});
                parsed.element = channel.value("element", uint16_t{0});
                request.channels.push_back(std::move(parsed));
            }
            const uint32_t subscriptionId = session.subscribeSeries(std::move(request));
            resp.ok = true;
            resp.payloadJson = nlohmann::json{{"subscriptionId", subscriptionId}}.dump();
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("subscribeSeries falhou: ") + e.what();
        }
        return resp;
    }
    if (msg.type == "acknowledgeSeries") {
        try {
            const auto payload=nlohmann::json::parse(msg.payloadJson);
            const bool accepted=session.acknowledgeSeries(payload.at("subscriptionId").get<uint32_t>(),
                payload.at("generation").get<uint64_t>(),payload.at("toSeq").get<uint64_t>(),
                payload.at("nextEventSeq").get<uint64_t>());
            resp.ok=true;resp.payloadJson=nlohmann::json{{"acknowledged",accepted}}.dump();
        } catch(const std::exception& e) {
            resp.ok=false;resp.error=std::string("acknowledgeSeries falhou: ")+e.what();
        }
        return resp;
    }
    if (msg.type == "unsubscribeSeries") {
        try {
            const nlohmann::json payload = nlohmann::json::parse(msg.payloadJson.empty() ? "{}" : msg.payloadJson);
            const bool removed = session.unsubscribeSeries(payload.at("subscriptionId").get<uint32_t>());
            resp.ok = true;
            resp.payloadJson = nlohmann::json{{"removed", removed}}.dump();
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("unsubscribeSeries falhou: ") + e.what();
        }
        return resp;
    }
    if (msg.type == "getTelemetryFrame") {
        try {
            const nlohmann::json payload = nlohmann::json::parse(msg.payloadJson.empty() ? "{}" : msg.payloadJson);
            const nlohmann::json& subscription = payload.contains("subscription")
                ? payload.at("subscription") : payload;

            std::vector<std::string> stateKeys;
            std::vector<uint32_t> stateIds;
            if (subscription.contains("items")) {
                stateKeys.reserve(subscription.at("items").size());
                stateIds.reserve(subscription.at("items").size());
                for (const auto& item : subscription.at("items")) {
                    stateKeys.push_back(item.at("key").get<std::string>());
                    stateIds.push_back(static_cast<uint32_t>(std::stoul(item.at("instanceId").get<std::string>())));
                }
            }

            const TelemetryFrameSnapshot frame = session.getTelemetryFrameSnapshot(stateIds);
            nlohmann::json states = nlohmann::json::object();
            static const char digits[] = "0123456789abcdef";
            for (size_t index = 0; index < frame.componentStates.size(); ++index) {
                const std::vector<uint8_t>& bytes = frame.componentStates[index];
                std::string hex;
                hex.reserve(bytes.size() * 2);
                for (uint8_t byte : bytes) {
                    hex.push_back(digits[byte >> 4]);
                    hex.push_back(digits[byte & 15]);
                }
                states[stateKeys[index]] = std::move(hex);
            }

            nlohmann::json voltages = nlohmann::json::object();
            nlohmann::json missingProbes = nlohmann::json::array();
            if (subscription.contains("probes") && !subscription.at("probes").empty()) {
                if (!frame.nodeVoltages) throw std::runtime_error("topologia ainda nao resolvida");
                for (const auto& probe : subscription.at("probes")) {
                    const std::string key = probe.at("key").get<std::string>();
                    const uint32_t instanceId =
                        static_cast<uint32_t>(std::stoul(probe.at("instanceId").get<std::string>()));
                    const std::string pinId = probe.at("pinId").get<std::string>();
                    const auto voltage = resolveNodeVoltage(*frame.nodeVoltages, instanceId, pinId);
                    if (voltage) voltages[key] = *voltage;
                    else missingProbes.push_back(key);
                }
            }

            nlohmann::json runtime{{"simulatedNs", frame.timestampNs}};
            if (const auto mcuVirtualNs = session.firstMcuVirtualTimeNs()) runtime["mcuVirtualNs"] = *mcuVirtualNs;

            // Séries: o que foi gravado desde `sinceSeq`, no mesmo IPC do tick. Cada linha custa ~24
            // bytes por coluna em JSON; um quarto do orçamento do frame fica para as séries e o resto
            // sai no tick seguinte (`more`).
            nlohmann::json series = nlohmann::json::array();
            bool seriesHasData = false;
            if (subscription.contains("series")) {
                const uint64_t seriesBudget = session.resourceGovernor().budget().telemetryQueueBytes / 4;
                uint64_t spent = 0;
                for (const auto& request : subscription.at("series")) {
                    const uint32_t id = request.at("subscriptionId").get<uint32_t>();
                    std::optional<uint64_t> generation;
                    if (request.contains("generation") && request.at("generation").is_number())
                        generation = request.at("generation").get<uint64_t>();
                    const uint64_t columns = std::max<uint64_t>(1, request.value("columns", uint64_t{8}));
                    const uint64_t rowBytes = 24 * (1 + columns);
                    const uint64_t remaining = seriesBudget > spent ? seriesBudget - spent : 0;
                    const uint32_t maxRows = static_cast<uint32_t>(std::clamp<uint64_t>(remaining / rowBytes, 1, 16384));
                    const std::optional<simulation::SeriesChunk> chunk = session.drainSeries(
                        id, generation, request.value("sinceSeq", uint64_t{0}), request.value("sinceEventSeq", uint64_t{0}), maxRows);
                    if (!chunk) { series.push_back({{"subscriptionId", id}, {"missing", true}}); continue; }
                    nlohmann::json events = nlohmann::json::array();
                    for (const simulation::SeriesEvent& event : chunk->events) {
                        nlohmann::json encoded{{"seq", event.seq}, {"tNs", event.timestampNs}, {"kind", event.kind}};
                        if (event.componentIndex != std::numeric_limits<uint32_t>::max())
                            encoded["instanceId"] = std::to_string(event.componentIndex);
                        if (!event.name.empty()) encoded["name"] = event.name;
                        if (std::isfinite(event.value)) encoded["value"] = event.value;
                        events.push_back(std::move(encoded));
                    }
                    seriesHasData = seriesHasData || chunk->toSeq > chunk->fromSeq || !chunk->events.empty();
                    spent += rowBytes * (chunk->toSeq - chunk->fromSeq);
                    series.push_back({{"subscriptionId", id}, {"generation", chunk->generation},
                                      {"fromSeq", chunk->fromSeq}, {"toSeq", chunk->toSeq}, {"lost", chunk->lost},
                                      {"more", chunk->more}, {"tNs", chunk->timestampsNs}, {"columns", chunk->columns},
                                      {"resolved", chunk->resolved}, {"events", std::move(events)},
                                      {"nextEventSeq", chunk->nextEventSeq}});
                }
            }

            const uint64_t sinceGeneration = payload.value("sinceGeneration", uint64_t{0});
            const std::string encodedFrame = nlohmann::json{
                {"planGeneration", frame.planGeneration},
                {"telemetryGeneration", frame.telemetryGeneration},
                {"timestampNs", frame.timestampNs},
                {"unchanged", !seriesHasData && sinceGeneration != 0 && sinceGeneration == frame.telemetryGeneration},
                {"groups", nlohmann::json{{"componentStates", std::move(states)},
                                           {"nodeVoltages", std::move(voltages)},
                                           {"runtime", std::move(runtime)},
                                           {"series", std::move(series)}}},
                {"missingProbes", std::move(missingProbes)}}.dump();
            if (encodedFrame.size() > session.resourceGovernor().budget().telemetryQueueBytes)
                throw std::runtime_error("frame serializado excede ResourceBudget");
            resp.ok = true;
            resp.payloadJson = encodedFrame;
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("getTelemetryFrame falhou: ") + e.what();
        }
        return resp;
    }
    if (msg.type == "resume") {
        session.beginExecutionIfNeeded();
        const uint64_t attemptedId = session.runtimeState().sessionExecutionId;
        try {
            session.scheduler().start();
            session.scheduler().resume();
        } catch (...) {
            session.abortExecutionIfCurrent(attemptedId);
            throw;
        }
        resp.ok = true;
        return resp;
    }
    if (msg.type == "settleMcuDebug") {
        try {
            const nlohmann::json payload = nlohmann::json::parse(msg.payloadJson);
            const uint32_t instanceId = static_cast<uint32_t>(std::stoul(payload.at("instanceId").get<std::string>()));
            session.settleMcuDebug(instanceId);
            resp.ok = true;
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("settleMcuDebug falhou: ") + e.what();
        }
        return resp;
    }
    if (msg.type == "stopMcuFirmware") {
        try {
            const nlohmann::json payload = nlohmann::json::parse(msg.payloadJson);
            const uint32_t instanceId = static_cast<uint32_t>(std::stoul(payload.at("instanceId").get<std::string>()));
            session.stopMcuFirmware(instanceId);
            resp.ok = true;
        } catch (const std::exception& e) {
            resp.ok = false; resp.error = std::string("stopMcuFirmware falhou: ") + e.what();
        }
        return resp;
    }
    if (msg.type == "getComponentHealth") {
        try {
            const nlohmann::json payload =
                msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            const uint32_t instanceId = static_cast<uint32_t>(std::stoul(payload.value("instanceId", std::string{"0"})));
            const PluginHealthStatus health = session.componentHealth(instanceId);
            const char* statusStr = health == PluginHealthStatus::Faulted ? "faulted"
                                     : health == PluginHealthStatus::Lagging ? "lagging"
                                                                              : "ok";
            resp.ok = true;
            resp.payloadJson = nlohmann::json{{"status", statusStr}}.dump();
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("getComponentHealth falhou: ") + e.what();
        }
        return resp;
    }

    // Leitura de corrente (opção 1 do plano de baixo custo: sem incógnita nova na matriz, lida sob
    // demanda do estado cacheado na última stamp() de cada componente -- ver
    // IComponentModel::current()/SimulationSession::componentCurrent). "hasCurrent": false quando o
    // componente não implementa isso (Ground, Tunnel, etc.) -- nunca erro, a Extension decide se
    // esconde o valor.
    if (msg.type == "getComponentCurrent") {
        try {
            const nlohmann::json payload =
                msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            const uint32_t instanceId = static_cast<uint32_t>(std::stoul(payload.value("instanceId", std::string{"0"})));
            const std::optional<double> current = session.componentCurrent(instanceId);
            resp.ok = true;
            resp.payloadJson = current
                ? nlohmann::json{{"hasCurrent", true}, {"current", *current}}.dump()
                : nlohmann::json{{"hasCurrent", false}}.dump();
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("getComponentCurrent falhou: ") + e.what();
        }
        return resp;
    }

    if (msg.type == "sendComponentEvent") {
        try {
            const nlohmann::json payload = nlohmann::json::parse(msg.payloadJson.empty() ? "{}" : msg.payloadJson);
            const uint32_t instanceId = std::stoul(payload.value("instanceId", "0"));
            ComponentEvent event;
            event.tag = payload.value("tag", 0u);
            event.a = payload.value("a", 0u);
            event.b = payload.value("b", 0u);
            event.c = payload.value("c", 0u);
            session.sendComponentEvent(instanceId, event);
            resp.ok = true;
            resp.payloadJson = R"({"delivered":true})";
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("sendComponentEvent falhou: ") + e.what();
        }
        return resp;
    }
    // Tensão atual do nó ao qual o pino `pinId` da instância `instanceId` está resolvido -- usado
    // pela Extension pra colorir/animar fios na Webview (vermelho/azul conforme tensão, ver
    // SimulIDE ConnectorLine::paint) sem precisar que cada fio seja "lido" via um instrumento. Só
    // leitura (nunca muda topologia/estado) — mesma ressalva de concorrência de getComponentState.
    if (msg.type == "getNodeVoltage") {
        try {
            const nlohmann::json payload =
                msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            const uint32_t instanceId = static_cast<uint32_t>(std::stoul(payload.value("instanceId", std::string{"0"})));
            const std::string pinId = payload.value("pinId", std::string{});
            // Fase 3 do redesign de concorrência (ver .claude/plans/idempotent-floating-cat.md):
            // lê do snapshot publicado em vez de `nodeVoltageOfPin` (que tomava o mutex do
            // Scheduler) -- getNodeVoltage é chamado continuamente por osciloscópio/LasecPlot, o
            // caminho mais sensível a head-of-line-blocking de todos. Nunca bloqueia, nunca falha
            // por "ocupado".
            const auto snapshot = session.currentSnapshot();
            if (!snapshot) throw std::runtime_error("topologia ainda nao resolvida");
            const auto voltage = lasecsimul::session::resolveNodeVoltage(*snapshot, instanceId, pinId);
            if (!voltage) throw std::out_of_range("pino inexistente: " + pinId);
            resp.ok = true;
            resp.payloadJson = nlohmann::json{{"voltage", *voltage}}.dump();
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("getNodeVoltage falhou: ") + e.what();
        }
        return resp;
    }
    if (msg.type == "getNodeVoltages") {
        try {
            const nlohmann::json payload = nlohmann::json::parse(msg.payloadJson);
            nlohmann::json values = nlohmann::json::object();
            const auto snapshot = session.currentSnapshot();
            if (!snapshot) throw std::runtime_error("topologia ainda nao resolvida");
            for (const auto& probe : payload.at("probes")) {
                const std::string key = probe.at("key").get<std::string>();
                const uint32_t instanceId = static_cast<uint32_t>(std::stoul(probe.at("instanceId").get<std::string>()));
                const std::string pinId = probe.at("pinId").get<std::string>();
                const auto voltage = lasecsimul::session::resolveNodeVoltage(*snapshot, instanceId, pinId);
                if (!voltage) throw std::out_of_range("pino inexistente: " + pinId);
                values[key] = *voltage;
            }
            resp.ok = true;
            resp.payloadJson = nlohmann::json{{"values", values}}.dump();
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("getNodeVoltages falhou: ") + e.what();
        }
        return resp;
    }
    if (msg.type == "loadMcuFirmwareGroup") return loadCheckedMcuGroup(session,msg);
    if (msg.type == "loadMcuFirmware") {
        try {
            const nlohmann::json payload =
                msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            const uint32_t instanceId = static_cast<uint32_t>(std::stoul(payload.value("instanceId", std::string{"0"})));
            const std::string firmwarePath = payload.value("firmwarePath", std::string{});
            const std::string qemuBinaryOverride = payload.value("qemuBinaryOverride", std::string{});
            McuDebugOptions debug;
            if (payload.contains("gdbPort")) debug.gdbPort = payload["gdbPort"].get<uint16_t>();
            debug.startPaused = payload.value("startPaused", true);
            if (firmwarePath.empty()) throw std::runtime_error("caminho do firmware vazio");
            const std::string backend=payload.value("backend",std::string{"qemu"});
            if(backend=="lqemu") {
                if(debug.enabled())throw std::runtime_error("depurador GDB do backend checked ainda nao esta ligado ao IPC");
                mcu::CheckedFirmwareFile file;
                file.library=std::filesystem::u8path(payload.value("cpuLibrary",std::string{}));
                file.descriptor=std::filesystem::u8path(payload.value("chipDescriptor",std::string{}));file.firmware=std::filesystem::u8path(firmwarePath);
                const std::string format=payload.value("firmwareFormat",std::string{"auto"});
                if(format=="elf")file.format=mcu::CheckedFirmwareFile::Format::Elf;
                else if(format=="bin")file.format=mcu::CheckedFirmwareFile::Format::Raw;
                else if(format!="auto")throw std::runtime_error("formato de firmware checked invalido");
                if(payload.contains("rawBase")) {
                    uint64_t base;
                    if(payload["rawBase"].is_string()) {const auto value=payload["rawBase"].get<std::string>();size_t end=0;
                        if(value.empty() || value[0]=='-')throw std::runtime_error("rawBase invalido");base=std::stoull(value,&end,0);if(end!=value.size())throw std::runtime_error("rawBase invalido");}
                    else {if(!payload["rawBase"].is_number_unsigned())throw std::runtime_error("rawBase deve ser inteiro positivo ou string");base=payload["rawBase"].get<uint64_t>();}
                    if(base>UINT32_MAX)throw std::runtime_error("rawBase excede 32 bits");file.rawBase=static_cast<uint32_t>(base);
                }
                const auto identity=session.loadCheckedMcuFirmwareFile(instanceId,file);
                resp.ok=true;resp.payloadJson=nlohmann::json{{"backend","lqemu"},{"debug",false},{"gdbPort",0},
                    {"runtimeIdentity",{{"sessionExecutionId",std::to_string(identity.sessionExecutionId)},
                     {"runtimeInstanceId",std::to_string(identity.runtimeInstanceId)},{"launchGeneration",std::to_string(identity.launchGeneration)}}}}.dump();
                return resp;
            }
            if(backend!="qemu")throw std::runtime_error("backend de MCU desconhecido");
            const char* configuredHostId = std::getenv("LASECSIMUL_HOST_INSTANCE_ID");
#ifdef _WIN32
            const int coreProcessId = _getpid();
#else
            const int coreProcessId = getpid();
#endif
            const std::string hostInstanceId = configuredHostId && *configuredHostId
                ? configuredHostId
                : std::to_string(coreProcessId);
            const std::string arenaName = "lasecsimul-mcu-" + hostInstanceId + "-" +
                                          std::to_string(instanceId);
            const auto identity = session.loadMcuFirmware(instanceId, firmwarePath, arenaName, qemuBinaryOverride, debug);
            resp.ok = true;
            resp.payloadJson = nlohmann::json{
                {"gdbPort", debug.gdbPort},
                {"debug", debug.enabled()},
                {"runtimeIdentity", {
                    {"sessionExecutionId", std::to_string(identity.sessionExecutionId)},
                    {"runtimeInstanceId", std::to_string(identity.runtimeInstanceId)},
                    {"launchGeneration", std::to_string(identity.launchGeneration)},
                }},
            }.dump();
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("loadMcuFirmware falhou: ") + e.what();
        }
        return resp;
    }
    if (msg.type == "getMcuLogs") {
        try {
            const nlohmann::json payload =
                msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            const uint32_t instanceId = static_cast<uint32_t>(std::stoul(payload.value("instanceId", std::string{"0"})));
            resp.ok = true;
            resp.payloadJson = nlohmann::json{{"logs", session.mcuLogs(instanceId)}}.dump();
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("getMcuLogs falhou: ") + e.what();
        }
        return resp;
    }
    // "LasecSimul: Analyze VHDL" -- STANDALONE (sem instanceId): roda `ghdl -a/-e` (com cache) e
    // descoberta de portas contra um `GhdlBackend` descartável, ANTES de qualquer `addComponent`
    // existir pra essa instância (a Extension só sabe o pinset real depois disto, ver plano FPGA
    // Step 7 -- regeneração do símbolo via buildGenericSubcircuitPackage). Erro de compilação
    // (VHDL inválido) surge aqui como `resp.error`, fonte real do parser de diagnostics (Step 8,
    // Problems panel do VS Code) -- nunca de `addComponent`.
    if (msg.type == "analyzeFpga") {
        try {
            const nlohmann::json payload =
                msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            fpga::RtlCompileRequest request;
            if (payload.contains("sources") && payload["sources"].is_array()) {
                for (const auto& source : payload["sources"]) {
                    if (source.is_string()) request.sources.push_back(source.get<std::string>());
                }
            }
            request.topEntity = payload.value("topEntity", std::string{});
            request.standard = payload.value("standard", std::string{"08"});
            if (request.sources.empty()) throw std::runtime_error("nenhuma fonte VHDL informada");
            if (request.topEntity.empty()) throw std::runtime_error("topEntity vazio");

            fpga::GhdlBackendOptions options;
            options.ghdlBinary = payload.value("ghdlBinary", std::string{"ghdl"});
            options.vpiModulePath = payload.value("vpiModulePath", std::string{});
            options.cacheRootDir = payload.value("cacheRootDir", std::string{});
            options.sourceRootDir = payload.value("sourceRootDir", std::string{});
            if (options.vpiModulePath.empty()) throw std::runtime_error("vpiModulePath vazio");
            if (options.cacheRootDir.empty()) throw std::runtime_error("cacheRootDir vazio");

            fpga::GhdlBackend backend(options);
            const fpga::RtlCompileResult compileResult = backend.compile(request);
            if (!compileResult.ok) throw std::runtime_error(compileResult.log);

            const std::vector<fpga::PortSpec> ports = backend.discoverPorts();
            nlohmann::json portsJson = nlohmann::json::array();
            for (const fpga::PortSpec& port : ports) {
                nlohmann::json portJson{{"name", port.name},
                                        {"direction", port.isInput ? "in" : "out"},
                                        {"width", port.width},
                                        {"downto", port.downto}};
                if (port.leftIndex) portJson["leftIndex"] = *port.leftIndex;
                if (port.rightIndex) portJson["rightIndex"] = *port.rightIndex;
                portsJson.push_back(std::move(portJson));
            }
            resp.ok = true;
            resp.payloadJson = nlohmann::json{{"ports", std::move(portsJson)}, {"log", compileResult.log}}.dump();
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("analyzeFpga falhou: ") + e.what();
        }
        return resp;
    }
    if (msg.type == "setFpgaConfig") {
        try {
            const nlohmann::json payload =
                msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            const uint32_t instanceId = static_cast<uint32_t>(std::stoul(payload.value("instanceId", std::string{"0"})));
            std::vector<std::string> sources;
            if (payload.contains("sources") && payload["sources"].is_array()) {
                for (const auto& source : payload["sources"]) {
                    if (source.is_string()) sources.push_back(source.get<std::string>());
                }
            }
            session.setFpgaConfig(instanceId, std::move(sources), payload.value("topEntity", std::string{}),
                                  payload.value("standard", std::string{"08"}));
            resp.ok = true;
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("setFpgaConfig falhou: ") + e.what();
        }
        return resp;
    }
    if (msg.type == "runFpga") {
        try {
            const nlohmann::json payload =
                msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            const uint32_t instanceId = static_cast<uint32_t>(std::stoul(payload.value("instanceId", std::string{"0"})));
            session.runFpga(instanceId);
            resp.ok = true;
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("runFpga falhou: ") + e.what();
        }
        return resp;
    }
    if (msg.type == "stopFpga") {
        try {
            const nlohmann::json payload =
                msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            const uint32_t instanceId = static_cast<uint32_t>(std::stoul(payload.value("instanceId", std::string{"0"})));
            session.stopFpga(instanceId);
            resp.ok = true;
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("stopFpga falhou: ") + e.what();
        }
        return resp;
    }
    if (msg.type == "restartFpga") {
        try {
            const nlohmann::json payload =
                msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            const uint32_t instanceId = static_cast<uint32_t>(std::stoul(payload.value("instanceId", std::string{"0"})));
            session.restartFpga(instanceId);
            resp.ok = true;
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("restartFpga falhou: ") + e.what();
        }
        return resp;
    }
    if (msg.type == "getFpgaLogs") {
        try {
            const nlohmann::json payload =
                msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            const uint32_t instanceId = static_cast<uint32_t>(std::stoul(payload.value("instanceId", std::string{"0"})));
            resp.ok = true;
            resp.payloadJson = nlohmann::json{{"logs", session.fpgaLogs(instanceId)}}.dump();
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("getFpgaLogs falhou: ") + e.what();
        }
        return resp;
    }
    // Schema de propriedades por typeId (grupo/editor/min/max/opções/flags) — built-in (registrado em
    // registerBuiltinComponents) OU plugin (registrado por GlobalPluginCache::loadLibrary a partir do
    // .lsdevice) — `ComponentMetadataRegistry` é a MESMA fonte pros dois, sem distinção aqui. Só
    // leitura, sem payload de entrada; devolve tudo que já está registrado neste momento (chamar de
    // novo depois de um loadDeviceLibrary pega os typeIds novos também).
    if (msg.type == "getPropertySchemas") {
        try {
            const nlohmann::json payload =
                msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            // Sem "language" no payload (ou igual à língua-base de cada componente): devolve tudo na
            // língua-base de cada um, idêntico ao comportamento de antes desta resolução existir --
            // "language" é só um pedido de tradução, nunca obrigatório (ver lasecsimul.spec seção 6.3.3).
            const std::string requestedLanguage = payload.value("language", std::string{});
            nlohmann::json schemasByTypeId = nlohmann::json::object();
            // ABI v2 (.spec/archive/legacy-v2/lasecsimul-native-devices.spec) -- mapas IRMÃOS, ADITIVOS, não um campo a
            // mais dentro de schemasByTypeId[typeId]: manter schemasByTypeId[typeId] como array puro
            // preserva 100% de compatibilidade de wire com todo consumidor existente da Extension
            // (lê só o array de propertySchema); readoutFormatByTypeId/interactionKindByTypeId só
            // aparecem pra quem o device declarou, e consumidor antigo simplesmente ignora as chaves
            // novas do payload.
            nlohmann::json readoutFormatByTypeId = nlohmann::json::object();
            nlohmann::json interactionKindByTypeId = nlohmann::json::object();
            // `pinIdsByTypeId`: id ELÉTRICO real de cada pino, na mesma ordem que a factory usa como
            // fallback (ver `registerBuiltinMetadata`/`registerBuiltinComponents` acima) -- só
            // aparece pra typeId que declarou `pins` (built-ins com id canônico fixo, OU device/
            // subcircuit-file cujo `.lsdevice`/`.lssubcircuit` já populou `meta.pins` via
            // `interface[]`). Substitui a Extension manter uma tabela hardcoded 2ª cópia do mesmo
            // dado (ver .spec/archive/legacy-v2/lasecsimul-native-devices.spec).
            nlohmann::json pinIdsByTypeId = nlohmann::json::object();
            for (const auto& [typeId, meta] : pluginCache.metadata().all()) {
                const std::vector<PropertySchema> resolved = resolvePropertySchemaForLanguage(meta, requestedLanguage);
                nlohmann::json schemas = nlohmann::json::array();
                for (const PropertySchema& schema : resolved) {
                    schemas.push_back(propertySchemaToJson(schema));
                }
                schemasByTypeId[typeId] = std::move(schemas);
                if (meta.readoutFormat) readoutFormatByTypeId[typeId] = readoutFormatToJson(*meta.readoutFormat);
                if (meta.interactionKind) interactionKindByTypeId[typeId] = interactionKindToJson(*meta.interactionKind);
                if (!meta.pins.empty()) {
                    nlohmann::json pinIds = nlohmann::json::array();
                    for (const Pin& pin : meta.pins) pinIds.push_back(pin.id);
                    pinIdsByTypeId[typeId] = std::move(pinIds);
                }
            }
            resp.ok = true;
            resp.payloadJson = nlohmann::json{{"schemasByTypeId", schemasByTypeId},
                                               {"pinIdsByTypeId", pinIdsByTypeId},
                                               {"readoutFormatByTypeId", readoutFormatByTypeId},
                                               {"interactionKindByTypeId", interactionKindByTypeId}}
                                    .dump();
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("getPropertySchemas falhou: ") + e.what();
        }
        return resp;
    }
    if (msg.type == "loadDeviceLibrary") {
        try {
            const nlohmann::json payload =
                msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            const std::string libraryPath = payload.value("path", std::string{});
            pluginCache.loadLibrary(libraryPath);
            loadSubcircuitLibraryFile(libraryPath, session.subcircuits());
            // Reaplica: registra factory pra qualquer typeId que ficou ativo agora (chamar de novo
            // é idempotente — só reatribui no map, ver ComponentRegistry::registerFactory).
            session.registerKnownPluginTypes();
            session.registerKnownMcuTypes();
            resp.ok = true;
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("loadDeviceLibrary falhou: ") + e.what();
        }
        return resp;
    }
    // Registra UM `.lssubcircuit` avulso direto, sem exigir um `library.json` -- usado pelo bloco
    // genérico de subcircuito por caminho (Extension escolhe um arquivo numa propriedade; aqui só
    // registra a definição, `addComponent` com esse typeId continua sendo o mesmo caminho de sempre,
    // ver `.spec/archive/legacy-v2/lasecsimul-subcircuits.spec` seção 12). Payload: `{path: string}`.
    if (msg.type == "registerAdhocSubcircuit") {
        try {
            const nlohmann::json payload =
                msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            const std::string manifestPath = payload.value("path", std::string{});
            const bool replace = payload.value("replace", false);
            const bool returnPayload = payload.value("returnPayload", true);
            if (manifestPath.empty()) throw std::runtime_error("payload sem 'path'");
            const RegisteredSubcircuitInfo info =
                registerSubcircuitFromManifestRich(manifestPath, session.subcircuits(), {}, replace, returnPayload);
            resp.ok = true;
            if (returnPayload) resp.payloadJson = info.payload.dump();
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("registerAdhocSubcircuit falhou: ") + e.what();
        }
        return resp;
    }
    // Configura parâmetros operacionais do Scheduler em runtime. Payload (todos opcionais):
    // { targetStepUs: number, realTimeRate: number, maxNonLinearIterations: number }
    // realTimeRate=1: tempo real; 0: ilimitado. Core puro mantém 0 e a Extension escolhe 1.
    if (msg.type == "setSimulationConfig") {
        try {
            const nlohmann::json payload =
                msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            if (payload.contains("targetStepUs") && payload["targetStepUs"].is_number())
                session.scheduler().setTargetStepUs(payload["targetStepUs"].get<uint64_t>());
            if (payload.contains("realTimeRate") && payload["realTimeRate"].is_number())
                session.scheduler().setRealTimeRate(payload["realTimeRate"].get<double>());
            if (payload.contains("performanceProfiling") && payload["performanceProfiling"].is_boolean()) {
                const bool enabled = payload["performanceProfiling"].get<bool>();
                session.setPerformanceProfilingEnabled(enabled);
                server.setProfilingEnabled(enabled);
            }
            TransientSettings transient = session.transientSettings();
            if (payload.contains("maxNonLinearIterations") && payload["maxNonLinearIterations"].is_number())
                transient.maximumNewtonIterations = payload["maxNonLinearIterations"].get<uint32_t>();
            if (payload.contains("integrationMethod") && payload["integrationMethod"].is_string()) {
                const std::string method = payload["integrationMethod"].get<std::string>();
                if (method == "automatic") transient.method = IntegrationMethod::Automatic;
                else if (method == "backwardEuler") transient.method = IntegrationMethod::BackwardEuler;
                else if (method == "trapezoidal") transient.method = IntegrationMethod::Trapezoidal;
                else if (method == "gear2") transient.method = IntegrationMethod::Gear2;
                else throw std::invalid_argument("integrationMethod desconhecido");
            }
            if (payload.contains("initialStepNs")) transient.initialStepNs = payload["initialStepNs"].get<uint64_t>();
            if (payload.contains("minimumStepNs")) transient.minimumStepNs = payload["minimumStepNs"].get<uint64_t>();
            if (payload.contains("maximumStepNs")) transient.maximumStepNs = payload["maximumStepNs"].get<uint64_t>();
            if (payload.contains("relativeTolerance")) transient.relativeTolerance = payload["relativeTolerance"].get<double>();
            if (payload.contains("absoluteTolerance")) transient.absoluteTolerance = payload["absoluteTolerance"].get<double>();
            if (payload.contains("maximumNewtonIterations")) transient.maximumNewtonIterations = payload["maximumNewtonIterations"].get<uint32_t>();
            if (payload.contains("adaptiveTimeStep")) transient.adaptiveTimeStep = payload["adaptiveTimeStep"].get<bool>();
            session.setTransientSettings(transient);
            resp.ok = true;
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("setSimulationConfig falhou: ") + e.what();
        }
        return resp;
    }
    if (msg.type == "connectWire") {
        try {
            const nlohmann::json payload =
                msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            const WireEndpointsJson endpoints = parseWireEndpoints(payload, "connectWire");
            const uint32_t componentA = static_cast<uint32_t>(std::stoul(endpoints.fromComponentId));
            const uint32_t componentB = static_cast<uint32_t>(std::stoul(endpoints.toComponentId));
            session.connectWire(componentA, endpoints.fromPinId, componentB, endpoints.toPinId);
            resp.ok = true;
            resp.payloadJson = nlohmann::json{{"topologyRevision", session.wireTopologyRevision()}}.dump();
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("connectWire falhou: ") + e.what();
        }
        return resp;
    }
    // EX-6.1/EX-6.2 (.spec/archive/legacy-v2/lasecsimul-native-devices.spec) -- inverso de "connectWire", remove só
    // este fio sem reconstruir o circuito inteiro (antes, a Extension não tinha nenhum jeito de
    // remover um fio sem removeComponent+addComponent+connectWire de TODOS os componentes).
    if (msg.type == "disconnectWire") {
        try {
            const nlohmann::json payload =
                msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            const WireEndpointsJson endpoints = parseWireEndpoints(payload, "disconnectWire");
            const uint32_t componentA = static_cast<uint32_t>(std::stoul(endpoints.fromComponentId));
            const uint32_t componentB = static_cast<uint32_t>(std::stoul(endpoints.toComponentId));
            const bool removed = session.disconnectWire(componentA, endpoints.fromPinId, componentB, endpoints.toPinId);
            resp.ok = true;
            resp.payloadJson = nlohmann::json{{"removed", removed}, {"topologyRevision", session.wireTopologyRevision()}}.dump();
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("disconnectWire falhou: ") + e.what();
        }
        return resp;
    }
    if (msg.type == "applyWireTopologyTransaction") {
        try {
            const nlohmann::json payload =
                msg.payloadJson.empty() ? nlohmann::json::object() : nlohmann::json::parse(msg.payloadJson);
            if (!payload.contains("operations") || !payload["operations"].is_array())
                throw std::invalid_argument("operations precisa ser array");
            std::vector<session::WireTopologyOperation> operations;
            operations.reserve(payload["operations"].size());
            for (const auto& operationJson : payload["operations"]) {
                const WireEndpointsJson endpoints = parseWireEndpoints(operationJson, "applyWireTopologyTransaction");
                const std::string kind = operationJson.value("kind", std::string{});
                session::WireTopologyOperation operation;
                if (kind == "connect") operation.kind = session::WireTopologyOperation::Kind::Connect;
                else if (kind == "disconnect") operation.kind = session::WireTopologyOperation::Kind::Disconnect;
                else throw std::invalid_argument("kind precisa ser connect ou disconnect");
                operation.from = {static_cast<uint32_t>(std::stoul(endpoints.fromComponentId)), endpoints.fromPinId};
                operation.to = {static_cast<uint32_t>(std::stoul(endpoints.toComponentId)), endpoints.toPinId};
                operations.push_back(std::move(operation));
            }
            const uint64_t baseRevision = payload.value("baseRevision", uint64_t{0});
            const uint64_t topologyRevision = session.applyWireTopologyTransaction(baseRevision, operations);
            resp.ok = true;
            resp.payloadJson = nlohmann::json{{"applied", operations.size()}, {"topologyRevision", topologyRevision}}.dump();
        } catch (const std::exception& e) {
            resp.ok = false;
            resp.error = std::string("applyWireTopologyTransaction falhou: ") + e.what();
        }
        return resp;
    }

    // ── mensagem desconhecida ──────────────────────────────────────────────────
    resp.ok = false;
    resp.error = "tipo de mensagem desconhecido: " + msg.type;
    return resp;
}

} // namespace

// ── CoreApplication ────────────────────────────────────────────────────────────

CoreApplication::CoreApplication(CoreConfig config)
    : m_impl(std::make_unique<Impl>(std::move(config))) {
    registerBuiltinComponents(m_impl->session.components(), m_impl->pluginCache.metadata(), m_impl->session.scheduler(),
                              m_impl->protocolBus);
    m_impl->session.registerKnownPluginTypes();
    m_impl->session.registerKnownMcuTypes();

    m_impl->ipcServer.setMessageHandler([this](const IncomingMessage& msg) {
        return handleMessage(msg, m_impl->session, m_impl->ipcServer, m_impl->pluginCache);
    });
    m_impl->session.setPauseConditionTriggeredCallback([this](const PauseConditionTriggered& event) {
        nlohmann::json values=nlohmann::json::object();
        for(const auto& [name,value]:event.resolvedValues) {
            std::visit([&](const auto& v) {
                using T = std::decay_t<decltype(v)>;
                if constexpr (std::is_same_v<T, uint64_t>) {
                    // Preserve all 64 bus bits across JSON/JavaScript (whose
                    // numeric integer precision is limited to 53 bits).
                    values[name] = std::to_string(v);
                } else {
                    values[name] = v;
                }
            }, value);
        }
        if (!m_impl->ipcServer.sendNotification("pauseConditionTriggered", nlohmann::json{{"ownerId",event.ownerId},{"simulationTimeNs",event.simulationTimeNs},{"expression",event.expression},{"resolvedValues",values},{"error",event.error}}.dump())) {
            std::fprintf(stderr, "[Core] notificacao pauseConditionTriggered rejeitada pelo ResourceBudget\n");
        }
    });
    m_impl->session.setPythonFaultCallback([this](uint64_t timestampNs, const std::string& detail) {
        if (!m_impl->ipcServer.sendNotification("pythonRuntimeFault", nlohmann::json{
                {"simulationTimeNs", timestampNs}, {"detail", detail}}.dump())) {
            std::fprintf(stderr, "[Core] notificacao pythonRuntimeFault rejeitada pelo ResourceBudget\n");
        }
    });
}

CoreApplication::~CoreApplication() {
    // Finish while IPC/notification targets still exist. Session's destructor
    // is idempotent and also covers direct C++ clients.
    try{m_impl->session.shutdown();}catch(const std::exception& error){std::fprintf(stderr,"Core shutdown failed: %s\n",error.what());}
    catch(...){std::fprintf(stderr,"Core shutdown failed\n");}
}

int CoreApplication::run() {
    std::fprintf(stderr, "[Core] IPC escutando em '%s'\n", m_impl->config.pipeName.c_str());
    return m_impl->ipcServer.run();
}

session::SimulationSession& CoreApplication::sessionForTesting() { return m_impl->session; }

// ── parsing de argumentos ──────────────────────────────────────────────────────

CoreConfig parseArgs(int argc, char** argv) {
    CoreConfig cfg;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--pipe") == 0 && i + 1 < argc) {
            cfg.pipeName = argv[++i];
        } else if (std::strcmp(argv[i], "--resource-profile") == 0 && i + 1 < argc) {
            const std::string profile = argv[++i];
            if (profile == "automatic") cfg.resourceProfile = resources::ResourceProfile::Automatic;
            else if (profile == "desktop") cfg.resourceProfile = resources::ResourceProfile::Desktop;
            else if (profile == "shared-host") cfg.resourceProfile = resources::ResourceProfile::SharedHost;
            else {
                std::fprintf(stderr, "Perfil de recursos invalido: %s\n", profile.c_str());
                std::exit(1);
            }
        } else {
            std::fprintf(stderr,
                         "Uso: lasecsimul-core --pipe <nome> [--resource-profile automatic|desktop|shared-host]\n");
            std::exit(1);
        }
    }
    if (cfg.pipeName.empty()) {
        std::fprintf(stderr, "Uso: lasecsimul-core --pipe <nome-do-pipe>\n");
        std::exit(1);
    }
    return cfg;
}

} // namespace lasecsimul::app
