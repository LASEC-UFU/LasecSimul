#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>
#include "lasecsimul/IComponentModel.hpp"
#include "lasecsimul/PropertyDefinition.hpp"

namespace lasecsimul::components {

/**
 * Amplificador operacional -- porta de `SimulIDE-dev/src/components/active/op_amp.cpp`, com as
 * mesmas propriedades e a mesma saturação:
 *
 *  - `gain` (Gain, padrão 1000) e `outImpedance` (Out_Imped, padrão 1e-7 Ω = `low_imp`): a saída
 *    é uma fonte de tensão `gain*(V+ - V-)` saturada, atrás de `outImpedance` (Norton `out/outImp`).
 *  - `powerPins` (Power_Pins, padrão desligado): LIGADO, o componente tem os pinos `powerPos`/
 *    `powerNeg` (pin-4/pin-5) e a saída satura nas TENSÕES DESSES PINOS; DESLIGADO, os dois pinos
 *    não existem (somem do símbolo, como no SimulIDE) e a saída satura em `voltPos`/`voltNeg`
 *    (Volt_Pos/Volt_Neg, padrão 5 V e 0 V).
 *  - `switchPins` (Switch_Pins): só troca a posição dos pinos de alimentação no desenho.
 *
 * Os pinos vêm de `pinSpec()` (`resolveDynamicPins`): pin-1 (+), pin-2 (-), pin-3 (saída) sempre;
 * pin-4/pin-5 só com `powerPins` -- o mesmo conjunto que a Extension desenha (`dynamicLayout` do
 * catálogo).
 *
 * Solução: a saída é estampada NA MATRIZ como fonte controlada (`addControlledVoltageSource`),
 * conforme a região de operação vista na última solução -- linear: V(out) = gain*(V+ - V-);
 * saturada: V(out) = trilho. Converge quando a região não muda. Assim a malha fechada sai exata
 * numa solução, com qualquer fator de realimentação e com amp-ops em cascata. Iterar a saída fora
 * da matriz falhava: a sub-relaxação antiga (`alpha = 1/(1+gain)`) só reduzia o erro por `1-beta`
 * a cada iteração (somador de 3 entradas, beta = 0,25: ~48 iterações por mudança, no limite do
 * settle) e o degrau+secante do `voltChanged()` do SimulIDE, com três amp-ops em cascata se
 * mexendo juntos, errava a inclinação e deixava o filtro anti-aliasing 10x mais lento. O resultado
 * (ganho, impedância de saída e saturação) é o mesmo do SimulIDE.
 *
 * `powerPos`/`powerNeg` e as entradas só são LIDOS (como no SimulIDE, que nunca estampa corrente
 * neles); o framework dá a eles a condutância mínima até a terra (`leakagePinIndices`) para um pino
 * solto não deixar o grupo topológico singular.
 */
class OpAmp final : public IComponentModel {
public:
    struct Config {
        double gain = 1000.0;
        double outImpedance = 1e-7;
        bool powerPins = false;
        bool switchPins = false;
        double voltPos = 5.0;
        double voltNeg = 0.0;
    };

    static ComponentPinSpec pinSpec() {
        // Dois grupos de 1 pino contados pela mesma booleana: numeração global -> pin-4, pin-5.
        return ComponentPinSpec{{"pin-1", "pin-2", "pin-3"}, {{"pin-", "powerPins"}, {"pin-", "powerPins"}}};
    }

    explicit OpAmp(Config config) : m_config(config) { rebuildPins(); }

    const char* typeId() const override { return "active.opamp"; }
    std::span<Pin> pins() override { return m_pins; }

    bool isNonlinear() const override { return true; }
    bool hasConverged() const override { return m_converged; }

    std::span<const uint32_t> leakagePinIndices() const override {
        return m_config.powerPins ? std::span<const uint32_t>(kInputAndPowerIndices) : std::span<const uint32_t>(kInputIndices);
    }

    /** Corrente da saída (variável de ramo da fonte controlada). */
    uint32_t extraVariableCount() const override { return 1; }

    void stamp(MnaMatrixView& matrix) override {
        double voltPos = m_config.voltPos;
        double voltNeg = m_config.voltNeg;
        if (m_config.powerPins && m_pins.size() >= 5) {
            voltPos = matrix.getNodeVoltage(m_pins[kPowerPos]);
            voltNeg = matrix.getNodeVoltage(m_pins[kPowerNeg]);
        }
        const double vd = matrix.getNodeVoltage(m_pins[kInPlus]) - matrix.getNodeVoltage(m_pins[kInMinus]);
        const double linear = vd * m_config.gain;

        // Mesma regra do SimulIDE (`if(out > m_voltPos) out = m_voltPos; else if(out < m_voltNeg) ...`),
        // aplicada à região: da linear, satura se gain*vd passar de um trilho. Saturada, a saída está
        // presa no trilho e a malha de realimentação aberta -- vd lido ali pode ter o sinal invertido
        // (somador: saída em +V empurra V- para cima). Então só se FICA no trilho enquanto gain*vd
        // continua além dele; senão volta para a linear, nunca pula de um trilho direto para o outro
        // (isso oscilava +V/-V para sempre, sem convergir).
        Region region = Region::Linear;
        if (m_lastRegion == Region::High) region = linear > voltPos ? Region::High : Region::Linear;
        else if (m_lastRegion == Region::Low) region = linear < voltNeg ? Region::Low : Region::Linear;
        else if (linear > voltPos) region = Region::High;
        else if (linear < voltNeg) region = Region::Low;
        const double rail = region == Region::High ? voltPos : region == Region::Low ? voltNeg : 0.0;

        if (region == Region::Linear) {
            matrix.addControlledVoltageSource(m_pins[kOut], m_pins[kInPlus], m_pins[kInMinus],
                                              m_config.gain, 0.0, m_config.outImpedance);
        } else {
            matrix.addControlledVoltageSource(m_pins[kOut], m_pins[kInPlus], m_pins[kInMinus],
                                              0.0, rail, m_config.outImpedance);
        }
        m_lastOutputCurrent = matrix.getBranchCurrent();

        // A região vista agora é a que gerou a solução lida (e o trilho não se moveu): a solução já
        // é a desta estampa -- convergiu.
        m_converged = region == m_lastRegion && (region == Region::Linear || std::abs(rail - m_lastRail) < kAccuracy);
        m_lastRegion = region;
        m_lastRail = rail;
    }

    void postStep(uint64_t) override {} // puramente algébrico

    /** Corrente entregue pela saída (convenção passiva, ver Rail::current()). */
    std::optional<double> current() const override { return m_lastOutputCurrent; }

    size_t getState(uint8_t*, size_t) const override { return 0; }
    void setState(const uint8_t*, size_t) override {}

    std::vector<PropertyDescriptor> propertyDescriptors() override { return toPropertyDescriptors(properties()); }

    std::vector<PropertyDefinition> properties() {
        const std::vector<PropertySchema> schemas = propertySchema();
        const auto number = [this](const PropertySchema& schema, double Config::*field) {
            return PropertyDefinition{
                schema,
                [this, field] { return PropertyValue{m_config.*field}; },
                [this, schema, field](const PropertyValue& v) -> PropertyBindResult {
                    if (const std::optional<std::string> error = validatePropertyValue(schema, v)) return {false, *error};
                    m_config.*field = std::get<double>(v);
                    return {true, {}};
                },
            };
        };
        const auto flag = [this](const PropertySchema& schema, bool Config::*field) {
            return PropertyDefinition{
                schema,
                [this, field] { return PropertyValue{m_config.*field}; },
                [this, schema, field](const PropertyValue& v) -> PropertyBindResult {
                    if (const std::optional<std::string> error = validatePropertyValue(schema, v)) return {false, *error};
                    m_config.*field = std::get<bool>(v);
                    // Pinos recalculados AQUI: `SimulationSession::reregisterPinsIfChanged` só compara
                    // `pins()` antes/depois de `set()` (mesmo padrão de `AnalogMux`).
                    if (field == &Config::powerPins) rebuildPins();
                    return {true, {}};
                },
            };
        };
        return {
            number(schemas[0], &Config::gain),
            number(schemas[1], &Config::outImpedance),
            flag(schemas[2], &Config::powerPins),
            flag(schemas[3], &Config::switchPins),
            number(schemas[4], &Config::voltPos),
            number(schemas[5], &Config::voltNeg),
        };
    }

    /** Mesma ordem, nomes e padrões do SimulIDE (grupos "Main" e "Supply" do `op_amp.cpp`). */
    static std::vector<PropertySchema> propertySchema() {
        const auto make = [](std::string id, std::string label, std::string group, std::string unit,
                             PropertyValueKind kind, std::string editor, PropertyValue def, uint32_t flags = PropertySchemaNone) {
            PropertySchema s;
            s.id = std::move(id);
            s.label = std::move(label);
            s.group = std::move(group);
            s.unit = std::move(unit);
            s.valueKind = kind;
            s.editor = std::move(editor);
            s.defaultValue = std::move(def);
            s.flags = flags;
            return s;
        };
        PropertySchema gain = make("gain", "Ganho", "Principal", "", PropertyValueKind::Number, "number", 1000.0);
        gain.minValue = 1.0;
        PropertySchema outImp = make("outImpedance", "Impedância de saída", "Principal", "Ω", PropertyValueKind::Number, "number", 1e-7);
        outImp.minValue = 1e-7; // `low_imp`: o SimulIDE não aceita menos (`setOutImp`)
        return {
            gain,
            outImp,
            make("powerPins", "Usar pinos de alimentação", "Alimentação", "", PropertyValueKind::Bool, "checkbox", false,
                 PropertySchemaAffectsTopology | PropertySchemaAffectsPinCount),
            make("switchPins", "Inverter pinos de alimentação", "Alimentação", "", PropertyValueKind::Bool, "checkbox", false),
            make("voltPos", "V+", "Alimentação", "V", PropertyValueKind::Number, "number", 5.0),
            make("voltNeg", "V-", "Alimentação", "V", PropertyValueKind::Number, "number", 0.0),
        };
    }

    /** Config a partir das propriedades da instância (ausente = padrão do SimulIDE). */
    static Config configFrom(const std::unordered_map<std::string, PropertyValue>& properties) {
        Config c;
        const auto number = [&](const char* id, double fallback) {
            const auto it = properties.find(id);
            if (it == properties.end()) return fallback;
            if (const double* v = std::get_if<double>(&it->second)) return *v;
            return fallback;
        };
        const auto flag = [&](const char* id, bool fallback) {
            const auto it = properties.find(id);
            if (it == properties.end()) return fallback;
            if (const bool* v = std::get_if<bool>(&it->second)) return *v;
            return fallback;
        };
        c.gain = std::max(1.0, number("gain", c.gain));
        c.outImpedance = std::max(1e-7, number("outImpedance", c.outImpedance));
        c.powerPins = flag("powerPins", c.powerPins);
        c.switchPins = flag("switchPins", c.switchPins);
        c.voltPos = number("voltPos", c.voltPos);
        c.voltNeg = number("voltNeg", c.voltNeg);
        return c;
    }

private:
    enum class Region { Linear, High, Low };

    static constexpr double kAccuracy = 5e-6;  // `m_accuracy` do SimulIDE
    static constexpr size_t kInPlus = 0;
    static constexpr size_t kInMinus = 1;
    static constexpr size_t kOut = 2;
    static constexpr size_t kPowerPos = 3;
    static constexpr size_t kPowerNeg = 4;
    static constexpr std::array<uint32_t, 2> kInputIndices = {kInPlus, kInMinus};
    static constexpr std::array<uint32_t, 4> kInputAndPowerIndices = {kInPlus, kInMinus, kPowerPos, kPowerNeg};

    // Como o `if(out > m_voltPos) ... else if(out < m_voltNeg)` do SimulIDE: com trilhos invertidos
    // (V- acima de V+) o teto vence, sem a asserção de std::clamp.
    static double saturate(double value, double low, double high) {
        if (value > high) return high;
        if (value < low) return low;
        return value;
    }

    void rebuildPins() { m_pins = resolveDynamicPins(pinSpec(), {{"powerPins", PropertyValue{m_config.powerPins}}}); }

    Config m_config;
    std::vector<Pin> m_pins;
    Region m_lastRegion = Region::Linear; // região usada na estampa anterior
    double m_lastRail = 0.0;
    double m_lastOutputCurrent = 0.0;
    bool m_converged = false;
};

} // namespace lasecsimul::components
