#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>
#include <algorithm>
#include "CircuitGroup.hpp"
#include "Netlist.hpp"
#include "lasecsimul/IComponentModel.hpp"

namespace lasecsimul::simulation {

/** View de stamping. No hot path guarda apenas entradas nao nulas; nunca cria uma matriz NxN por componente. */
class ComponentMatrixView final : public lasecsimul::MnaMatrixView {
public:
    ComponentMatrixView(CircuitGroup& group, const std::unordered_map<std::string, uint32_t>& pins,
                        std::optional<uint32_t> extra = std::nullopt)
        : m_group(group), m_pins(pins), m_extra(extra) {}

    ComponentMatrixView(CircuitGroup& group, const std::unordered_map<std::string, uint32_t>& pins,
                        uint32_t owner, std::optional<uint32_t> extra = std::nullopt)
        : m_group(group), m_pins(pins), m_extra(extra), m_owner(owner),
          m_pending(&m_group.beginPendingStamp(owner)) {}

    /** `componentPins` = IComponentModel::pins() do dono e `localIndexByOrdinal` o índice local de
     * cada um, na mesma ordem: um Pin desse array resolve pela posição, sem hash. */
    ComponentMatrixView(CircuitGroup& group, const std::unordered_map<std::string, uint32_t>& pins,
                        uint32_t owner, std::optional<uint32_t> extra, std::span<const Pin> componentPins,
                        const std::vector<uint32_t>& localIndexByOrdinal)
        : ComponentMatrixView(group, pins, owner, extra) {
        if (localIndexByOrdinal.size() == componentPins.size()) {
            m_componentPins = componentPins;
            m_localIndexByOrdinal = localIndexByOrdinal.data();
        }
    }

    void commit() {
        if (!m_owner || m_committed) return;
        m_group.commitPendingStamp(*m_owner);
        m_committed = true;
    }

    void addConductance(const Pin& a, const Pin& b, double value) override {
        const uint32_t ia = index(a), ib = index(b);
        addMatrix(ia, ia, value); addMatrix(ib, ib, value);
        addMatrix(ia, ib, -value); addMatrix(ib, ia, -value);
    }
    void addCurrent(const Pin& a, const Pin& b, double value) override {
        addRhs(index(a), -value); addRhs(index(b), value);
    }
    void addConductanceToGround(const Pin& pin, double value) override { addMatrix(index(pin), index(pin), value); }
    void addCurrentToGround(const Pin& pin, double value) override { addRhs(index(pin), value); }
    void addVoltageSource(const Pin& a, const Pin& b, double volts) override {
        if (!m_extra) throw std::runtime_error("fonte de tensao sem variavel extra");
        const uint32_t ia = index(a), ib = index(b), ik = *m_extra;
        addMatrix(ia, ik, 1.0); addMatrix(ib, ik, -1.0);
        addMatrix(ik, ia, 1.0); addMatrix(ik, ib, -1.0);
        setRhs(ik, volts);
    }
    void addControlledVoltageSource(const Pin& out, const Pin& ctrlPlus, const Pin& ctrlMinus,
                                    double gain, double offsetVolts, double seriesOhms) override {
        if (!m_extra) throw std::runtime_error("fonte controlada sem variavel extra");
        const uint32_t io = index(out), ik = *m_extra;
        addMatrix(io, ik, 1.0); // KCL de out: a corrente de ramo sai de out (como addVoltageSource)
        addMatrix(ik, io, 1.0); // V(out) - gain*(V+ - V-) - R*I = offset
        if (gain != 0.0) {
            addMatrix(ik, index(ctrlPlus), -gain);
            addMatrix(ik, index(ctrlMinus), gain);
        }
        if (seriesOhms != 0.0) addMatrix(ik, ik, -seriesOhms);
        setRhs(ik, offsetVolts);
    }
    double getNodeVoltage(const Pin& pin) const override {
        const uint32_t local = index(pin);
        return local == kReferenceLocalIndex ? 0.0 : m_group.valueOf(local); // o terra é a referência
    }
    double getBranchCurrent() const override {
        if (!m_extra) throw std::runtime_error("corrente de ramo sem variavel extra");
        return m_group.valueOf(*m_extra);
    }

private:
    // Um stamp costuma tocar o mesmo pino várias vezes seguidas (condutância, corrente, tensão): o
    // último pino resolvido evita um hash de string por operação. Compara o id (um Pin temporário
    // pode reaparecer no mesmo endereço com outro id); a chave aponta para o mapa, que não muda
    // durante a view.
    uint32_t index(const Pin& pin) const {
        if (m_localIndexByOrdinal) {
            // Endereço dentro do próprio array de pinos do componente: é aquele pino (nenhum Pin
            // temporário aponta para dentro dele).
            const auto address = reinterpret_cast<std::uintptr_t>(&pin);
            const auto base = reinterpret_cast<std::uintptr_t>(m_componentPins.data());
            if (address >= base && address < base + m_componentPins.size_bytes() && (address - base) % sizeof(Pin) == 0) {
                const uint32_t local = m_localIndexByOrdinal[(address - base) / sizeof(Pin)];
                if (local != UINT32_MAX) return local;
            }
        }
        if (m_lastId && pin.id == *m_lastId) return m_lastIndex;
        const auto it = m_pins.find(pin.id);
        if (it == m_pins.end()) throw std::runtime_error("Pin desconhecido nesta view: " + pin.id);
        m_lastId = &it->first;
        m_lastIndex = it->second;
        return it->second;
    }
    // Uma linha ou coluna do nó de referência (o terra) não existe: o stamp nela é descartado, como no MNA de livro.
    void addMatrix(uint32_t row, uint32_t column, double value) {
        if (row == kReferenceLocalIndex || column == kReferenceLocalIndex) return;
        if (!m_pending) { m_group.admittance()(row, column) += value; return; }
        CircuitGroup::addPendingMatrix(*m_pending, row, column, value);
    }
    void addRhs(uint32_t row, double value) {
        if (row == kReferenceLocalIndex) return;
        if (!m_pending) { m_group.rhs()(row) += value; return; }
        CircuitGroup::addPendingRhs(*m_pending, row, value);
    }
    void setRhs(uint32_t row, double value) {
        if (row == kReferenceLocalIndex) return;
        if (!m_pending) { m_group.rhs()(row) = value; return; }
        CircuitGroup::addPendingRhs(*m_pending, row, value, true);
    }

    CircuitGroup& m_group;
    const std::unordered_map<std::string, uint32_t>& m_pins;
    std::optional<uint32_t> m_extra;
    std::optional<uint32_t> m_owner;
    CircuitGroup::StampContribution* m_pending = nullptr; // a de m_owner, de beginPendingStamp()
    std::span<const Pin> m_componentPins;
    const uint32_t* m_localIndexByOrdinal = nullptr;
    mutable const std::string* m_lastId = nullptr;
    mutable uint32_t m_lastIndex = 0;
    bool m_committed = false;
};

/** O que um componente de pinos independentes (IComponentModel::pinsElectricallyIndependent) pôs em cada pino no
 * último stamp: a condutância e a corrente para a terra. Guardado entre stamps para só tocar os grupos cujos pinos
 * mudaram: um MCU é reestampado a cada mudança de saída e tem dezenas de pinos, cada um no seu grupo. */
struct IndependentPinStamps {
    struct PinStamp {
        double conductance = 0.0;
        double current = 0.0;
    };
    std::vector<PinStamp> committed, pending;
    bool valid = false; // false: o próximo commit escreve todos os grupos (topologia nova)
    // Rascunho do commit, guardado para não alocar a cada stamp.
    std::vector<uint32_t> changedGroups;
    std::vector<CircuitGroup::MatrixStampEntry> matrix;
    std::vector<CircuitGroup::RhsStampEntry> rhs;
};

/** View de stamping de um componente de pinos independentes: cada pino vai ao grupo dele (o Netlist não juntou as
 * redes dos pinos). Só aceita o que o contrato permite -- condutância e corrente para a terra, e a tensão do nó.
 * Sem `stamps` é só leitura (instrumentos que leem a solução). */
class IndependentPinsMatrixView final : public lasecsimul::MnaMatrixView {
public:
    /** `resolution.localIndexByPinOrdinal`/`groupIndexByPinOrdinal` já montados na ordem de `componentPins`. */
    IndependentPinsMatrixView(std::vector<CircuitGroup>& groups, const ComponentStampResolution& resolution,
                              uint32_t owner, std::span<const Pin> componentPins, IndependentPinStamps* stamps)
        : m_groups(groups), m_resolution(resolution), m_owner(owner), m_componentPins(componentPins), m_stamps(stamps) {
        if (m_stamps) m_stamps->pending.assign(componentPins.size(), {});
    }

    void addConductanceToGround(const Pin& pin, double value) override { writable().pending[ordinal(pin)].conductance += value; }
    void addCurrentToGround(const Pin& pin, double value) override { writable().pending[ordinal(pin)].current += value; }
    void addConductance(const Pin& a, const Pin&, double) override { violation("addConductance", a); }
    void addCurrent(const Pin& a, const Pin&, double) override { violation("addCurrent", a); }
    void addVoltageSource(const Pin& a, const Pin&, double) override { violation("addVoltageSource", a); }
    void addControlledVoltageSource(const Pin& out, const Pin&, const Pin&, double, double, double) override {
        violation("addControlledVoltageSource", out);
    }
    double getNodeVoltage(const Pin& pin) const override {
        const size_t at = ordinal(pin);
        const uint32_t local = m_resolution.localIndexByPinOrdinal[at], group = m_resolution.groupIndexByPinOrdinal[at];
        if (local == UINT32_MAX || group >= m_groups.size()) return 0.0;
        return m_groups[group].valueOf(local);
    }
    double getBranchCurrent() const override {
        throw std::runtime_error("componente de pinos independentes sem variavel extra");
    }

    /** Escreve nos grupos o que mudou desde o último commit; os grupos dos outros pinos nem são tocados. */
    void commit() {
        if (!m_stamps) return;
        IndependentPinStamps& s = *m_stamps;
        const size_t count = s.pending.size();
        const bool all = !s.valid || s.committed.size() != count;
        std::vector<uint32_t>& changedGroups = s.changedGroups;
        changedGroups.clear();
        for (size_t at = 0; at < count; ++at) {
            const uint32_t group = m_resolution.groupIndexByPinOrdinal[at];
            if (group >= m_groups.size() || m_resolution.localIndexByPinOrdinal[at] == UINT32_MAX) continue;
            if (!all && s.pending[at].conductance == s.committed[at].conductance &&
                s.pending[at].current == s.committed[at].current) continue;
            if (std::find(changedGroups.begin(), changedGroups.end(), group) == changedGroups.end())
                changedGroups.push_back(group);
        }
        for (const uint32_t group : changedGroups) {
            // Todos os pinos deste componente no grupo (dois pinos ligados entre si caem no mesmo nó), na ordem dos pinos.
            s.matrix.clear();
            s.rhs.clear();
            for (size_t at = 0; at < count; ++at) {
                if (m_resolution.groupIndexByPinOrdinal[at] != group) continue;
                const uint32_t local = m_resolution.localIndexByPinOrdinal[at];
                if (local == UINT32_MAX) continue;
                const IndependentPinStamps::PinStamp& pin = s.pending[at];
                if (pin.conductance != 0.0) accumulate(s.matrix, local, pin.conductance);
                if (pin.current != 0.0) accumulate(s.rhs, local, pin.current);
            }
            m_groups[group].replaceStamp(m_owner, s.matrix, s.rhs);
        }
        s.committed = s.pending;
        s.valid = true;
    }

private:
    static void accumulate(std::vector<CircuitGroup::MatrixStampEntry>& entries, uint32_t local, double value) {
        for (CircuitGroup::MatrixStampEntry& entry : entries)
            if (entry.row == local) { entry.value += value; return; }
        entries.push_back({local, local, value});
    }
    static void accumulate(std::vector<CircuitGroup::RhsStampEntry>& entries, uint32_t local, double value) {
        for (CircuitGroup::RhsStampEntry& entry : entries)
            if (entry.row == local) { entry.value += value; return; }
        entries.push_back({local, value});
    }
    IndependentPinStamps& writable() const {
        if (!m_stamps) throw std::runtime_error("view de leitura: componente de pinos independentes fora do stamp");
        return *m_stamps;
    }
    [[noreturn]] static void violation(const char* operation, const Pin& pin) {
        throw std::logic_error(std::string(operation) + " num componente de pinos independentes (pino " + pin.id +
                               "): ele declarou pinsElectricallyIndependent()");
    }
    size_t ordinal(const Pin& pin) const {
        const auto address = reinterpret_cast<std::uintptr_t>(&pin);
        const auto base = reinterpret_cast<std::uintptr_t>(m_componentPins.data());
        if (address >= base && address < base + m_componentPins.size_bytes() && (address - base) % sizeof(Pin) == 0)
            return (address - base) / sizeof(Pin);
        for (size_t at = 0; at < m_componentPins.size(); ++at)
            if (m_componentPins[at].id == pin.id) return at;
        throw std::runtime_error("Pin desconhecido nesta view: " + pin.id);
    }

    std::vector<CircuitGroup>& m_groups;
    const ComponentStampResolution& m_resolution;
    uint32_t m_owner;
    std::span<const Pin> m_componentPins;
    IndependentPinStamps* m_stamps;
};

} // namespace lasecsimul::simulation
