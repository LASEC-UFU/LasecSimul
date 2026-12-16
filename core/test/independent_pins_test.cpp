// Componentes de pinos independentes (IComponentModel::pinsElectricallyIndependent): o Netlist não junta as redes dos
// pinos num grupo só, e o stamp de cada pino vai ao grupo da rede dele. A solução tem de ser a mesma de um componente
// igual que não declara isso (sistema em blocos: resolver cada bloco ou a matriz inteira dá o mesmo), com uma mudança
// de saída, com dois pinos na mesma rede e depois de fios novos e retirados. Mesmo padrão de circuit_group_reuse_test.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <memory>
#include "components/other/Ground.hpp"
#include "components/passive/Resistor.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "session/SimulationSession.hpp"

using namespace lasecsimul;
using namespace lasecsimul::registry;
using namespace lasecsimul::plugins;
using namespace lasecsimul::session;

namespace {

constexpr uint32_t kSetLevelTag = 0x7E57;

// Quatro pinos como os de um MCU: cada um dirige (Norton de 40 ohms) ou flutua (1e-7 S) contra a terra.
class Driver final : public IComponentModel {
public:
    explicit Driver(bool independent) : m_independent(independent) {}
    const char* typeId() const override { return m_independent ? "test.independent_driver" : "test.dependent_driver"; }
    std::span<Pin> pins() override { return m_pins; }
    bool pinsElectricallyIndependent() const override { return m_independent; }
    void stamp(MnaMatrixView& matrix) override {
        for (size_t i = 0; i < m_pins.size(); ++i) {
            m_seen[i] = matrix.getNodeVoltage(m_pins[i]);
            if (m_drive[i] < 0.0) {
                matrix.addConductanceToGround(m_pins[i], 1e-7);
                continue;
            }
            matrix.addConductanceToGround(m_pins[i], 1.0 / 40.0);
            matrix.addCurrentToGround(m_pins[i], m_drive[i] / 40.0);
        }
    }
    void onEvent(const ComponentEvent& event) override {
        if (event.tag == kSetLevelTag && event.a < m_drive.size()) m_drive[event.a] = event.b == 0xFFFF ? -1.0 : event.b / 1000.0;
    }
    void postStep(uint64_t) override {}
    size_t getState(uint8_t*, size_t) const override { return 0; }
    void setState(const uint8_t*, size_t) override {}

private:
    bool m_independent;
    std::array<Pin, 4> m_pins{Pin{"a"}, Pin{"b"}, Pin{"c"}, Pin{"d"}};
    std::array<double, 4> m_drive{3.3, 3.3, -1.0, 3.3}; // c flutua
    std::array<double, 4> m_seen{};
};

void registerTestComponents(ComponentRegistry& components) {
    components.registerFactory("passive.resistor", [](const ComponentParams& params) {
        return std::make_unique<components::Resistor>(std::array<Pin, 2>{Pin{"p1"}, Pin{"p2"}},
                                                        params.property("resistance", 1000.0));
    });
    components.registerFactory("other.ground", [](const ComponentParams&) {
        return std::make_unique<components::Ground>(Pin{"pin"});
    });
    components.registerFactory("test.independent_driver", [](const ComponentParams&) { return std::make_unique<Driver>(true); });
    components.registerFactory("test.dependent_driver", [](const ComponentParams&) { return std::make_unique<Driver>(false); });
}

ComponentParams withResistance(double r) {
    ComponentParams p;
    p.properties["resistance"] = r;
    return p;
}

bool settleWithin(SimulationSession& session, int limit = 200) {
    for (int i = 0; i < limit; ++i) if (!session.settleStep()) return true;
    return false;
}

// a -- R1 1k -- m -- R2 1k -- terra 1; b e d no mesmo fio -- R3 2k -- terra 2; c solto.
struct Board {
    explicit Board(GlobalPluginCache& cache, const char* driverType) : session(cache) {
        registerTestComponents(session.components());
        driver = session.addComponent(driverType, {});
        r1 = session.addComponent("passive.resistor", withResistance(1000.0));
        r2 = session.addComponent("passive.resistor", withResistance(1000.0));
        r3 = session.addComponent("passive.resistor", withResistance(2000.0));
        ground1 = session.addComponent("other.ground", {});
        ground2 = session.addComponent("other.ground", {});
        session.connectWire(driver, "a", r1, "p1");
        session.connectWire(r1, "p2", r2, "p1");
        session.connectWire(r2, "p2", ground1, "pin");
        session.connectWire(driver, "b", r3, "p1");
        session.connectWire(driver, "d", driver, "b");
        session.connectWire(r3, "p2", ground2, "pin");
    }
    std::array<double, 5> voltages() {
        return {session.nodeVoltageOfPin(driver, "a"), session.nodeVoltageOfPin(r1, "p2"), session.nodeVoltageOfPin(driver, "b"),
                session.nodeVoltageOfPin(driver, "c"), session.nodeVoltageOfPin(driver, "d")};
    }
    size_t groups() {
        const auto plan = session.simulationPlan();
        return plan && plan->electrical ? plan->electrical->groups.size() : 0;
    }
    SimulationSession session;
    uint32_t driver = 0, r1 = 0, r2 = 0, r3 = 0, ground1 = 0, ground2 = 0;
};

bool sameVoltages(const char* stage, Board& independent, Board& dependent) {
    const auto a = independent.voltages(), b = dependent.voltages();
    bool ok = true;
    for (size_t i = 0; i < a.size(); ++i) {
        // 1e-10: separados, os grupos de um e dois nos saem por conta direta, exatos; juntos, a LU do grupo inteiro erra na
        // 11a casa (1,8 V contra 1,800000000014).
        if (std::abs(a[i] - b[i]) > 1e-10 * std::max(1.0, std::abs(b[i]))) {
            std::fprintf(stderr, "FALHOU (%s): tensao %zu deu %.15f com pinos independentes e %.15f sem\n", stage, i, a[i], b[i]);
            ok = false;
        }
    }
    return ok;
}

bool closeTo(const char* what, double actual, double expected) {
    if (std::abs(actual - expected) < 1e-6) return true;
    std::fprintf(stderr, "FALHOU: %s deveria ser %.6f, deu %.6f\n", what, expected, actual);
    return false;
}

} // namespace

int main() {
    GlobalPluginCache cache;
    Board independent(cache, "test.independent_driver");
    Board dependent(cache, "test.dependent_driver");
    bool ok = settleWithin(independent.session) && settleWithin(dependent.session);
    if (!ok) std::fprintf(stderr, "FALHOU: settle inicial nao estabilizou\n");

    ok = sameVoltages("inicio", independent, dependent) && ok;
    const auto v = independent.voltages();
    ok = closeTo("V(a)", v[0], 3.3 * 2000.0 / 2040.0) && ok;
    ok = closeTo("V(m)", v[1], 3.3 * 1000.0 / 2040.0) && ok;
    ok = closeTo("V(b), dois drivers em paralelo", v[2], 3.3 * 2000.0 / 2020.0) && ok;
    ok = closeTo("V(c) solto", v[3], 0.0) && ok;
    // Sem a declaração tudo cai num grupo (o driver junta as redes); com ela, um grupo por rede: {a, m}, {b, d}, {c}
    // (o nó de cada terra é a referência, fora dos grupos; com LASECSIMUL_GROUND_REFERENCE=0 ele entra no grupo da
    // rede dele, e a contagem é a mesma).
    const size_t independentGroups = independent.groups(), dependentGroups = dependent.groups();
    if (dependentGroups != 1 || independentGroups != 3) {
        std::fprintf(stderr, "FALHOU: grupos %zu com pinos independentes (esperado 3) e %zu sem (esperado 1)\n",
                     independentGroups, dependentGroups);
        ok = false;
    }

    // Uma saída muda (a desce, c passa a dirigir 1,8 V): só os grupos desses pinos mudam, e o resultado é o mesmo.
    for (Board* board : {&independent, &dependent}) {
        board->session.sendComponentEvent(board->driver, ComponentEvent{kSetLevelTag, 0, 0, 0});
        board->session.sendComponentEvent(board->driver, ComponentEvent{kSetLevelTag, 2, 1800, 0});
        if (!settleWithin(board->session)) { std::fprintf(stderr, "FALHOU: settle depois da mudanca\n"); ok = false; }
    }
    ok = sameVoltages("saidas mudaram", independent, dependent) && ok;
    ok = closeTo("V(a) em baixo", independent.voltages()[0], 0.0) && ok;
    ok = closeTo("V(c) dirigido", independent.voltages()[3], 1.8) && ok;

    // Fios novos (o caminho que reaproveita grupos) e retirados (o que reconstrói tudo), várias vezes.
    for (int round = 0; round < 6; ++round) {
        for (Board* board : {&independent, &dependent}) {
            if (round % 2 == 0) board->session.connectWire(board->driver, "c", board->r1, "p2");
            else board->session.disconnectWire(board->driver, "c", board->r1, "p2");
            board->session.sendComponentEvent(board->driver, ComponentEvent{kSetLevelTag, 0, round % 3 == 0 ? 3300u : 0u, 0});
            if (!settleWithin(board->session)) {
                std::fprintf(stderr, "FALHOU: settle da rodada %d\n", round);
                ok = false;
            }
        }
        char stage[32];
        std::snprintf(stage, sizeof stage, "rodada %d", round);
        ok = sameVoltages(stage, independent, dependent) && ok;
        const size_t expected = round % 2 == 0 ? 2 : 3; // c ligado a m junta {a, m, c} num grupo
        if (independent.groups() != expected) {
            std::fprintf(stderr, "FALHOU (%s): %zu grupos com pinos independentes, esperado %zu\n", stage, independent.groups(), expected);
            ok = false;
        }
    }

    if (ok) std::printf("OK: pinos independentes dao a mesma solucao em grupos separados, com saidas mudando e fios novos e retirados.\n");
    return ok ? 0 : 1;
}
