// Regressão 2026-12-09 (estudo_prova2.lsproj): dois somadores com amp-op no MESMO grupo elétrico
// de um ESP32 eram declarados singulares e o grupo inteiro lia 0 V. A equilibração usava
// 1/sqrt(|diag|) também na linha da fonte controlada, cuja diagonal é a impedância de saída
// (1e-7 Ω): entradas ~4e9 na matriz equilibrada. Um bloco legítimo e fracamente aterrado no mesmo
// grupo (LED apagado atrás de um pino de MCU em alta impedância) bastava para o rcond estimado cair
// abaixo de 1e-14. O sistema é bem posto -- o teste exige solução correta, não singular.
#include <cmath>
#include <cstdio>
#include <string>
#include <unordered_map>
#include "simulation/CircuitGroup.hpp"
#include "simulation/ComponentMatrixView.hpp"

using namespace lasecsimul;
using namespace lasecsimul::simulation;

namespace {

constexpr double kGain = 1e4;
constexpr double kOutImpedance = 1e-7;
constexpr double kNorton = 1e9;

struct Summer {
    std::string in, minus, out;
    double inputVolts;
};

double idealSummerOutput(double inputVolts, double railVolts) { return -(inputVolts + railVolts); }

} // namespace

int main() {
    // Nós: 0 terra, 1 trilho -1,65 V, 2 pino de MCU (alta impedância), 3 anodo do LED,
    // 4..9 os dois somadores. Variáveis extras: 10 e 11 (corrente de saída dos amp-ops).
    const std::unordered_map<std::string, uint32_t> map{
        {"gnd", 0}, {"rail", 1}, {"mcu", 2}, {"led", 3},
        {"inA", 4}, {"minusA", 5}, {"outA", 6}, {"inB", 7}, {"minusB", 8}, {"outB", 9}};
    CircuitGroup group({0, 1, 2, 3, 4, 5, 6, 7, 8, 9}, 2);
    const auto pin = [](const char* id) { return Pin{id}; };
    uint32_t owner = 1;

    ComponentMatrixView ground(group, map, owner++);
    ground.addConductanceToGround(pin("gnd"), kNorton);
    ground.commit();

    const double railVolts = -1.65;
    ComponentMatrixView rail(group, map, owner++);
    rail.addConductanceToGround(pin("rail"), kNorton);
    rail.addCurrentToGround(pin("rail"), kNorton * railVolts);
    rail.commit();

    // Pino de MCU em entrada (fuga 1e-7 S) -> 100 Ω -> LED apagado (1e-9 S) -> terra.
    ComponentMatrixView ledBranch(group, map, owner++);
    ledBranch.addConductanceToGround(pin("mcu"), 1e-7);
    ledBranch.addConductance(pin("mcu"), pin("led"), 0.01);
    ledBranch.addConductance(pin("led"), pin("gnd"), 1e-9);
    ledBranch.commit();

    const Summer summers[] = {{"inA", "minusA", "outA", 0.3}, {"inB", "minusB", "outB", 0.2}};
    uint32_t extra = 10;
    uint32_t opampOwnerA = 0;
    for (const Summer& s : summers) {
        ComponentMatrixView source(group, map, owner++);
        source.addConductanceToGround(pin(s.in.c_str()), kNorton);
        source.addCurrentToGround(pin(s.in.c_str()), kNorton * s.inputVolts);
        source.commit();

        ComponentMatrixView resistors(group, map, owner++);
        const double g = 1.0 / 30000.0;
        resistors.addConductance(pin(s.in.c_str()), pin(s.minus.c_str()), g);
        resistors.addConductance(pin("rail"), pin(s.minus.c_str()), g);
        resistors.addConductance(pin(s.minus.c_str()), pin(s.out.c_str()), g);
        resistors.commit();

        // Amp-op inversor: V+ no terra, estampa linear de OpAmp::stamp() + LeakageGuard das entradas.
        if (s.out == "outA") opampOwnerA = owner;
        ComponentMatrixView opamp(group, map, owner++, extra++);
        opamp.addControlledVoltageSource(pin(s.out.c_str()), pin("gnd"), pin(s.minus.c_str()), kGain, 0.0, kOutImpedance);
        opamp.addConductanceToGround(pin("gnd"), 1e-9);
        opamp.addConductanceToGround(pin(s.minus.c_str()), 1e-9);
        opamp.commit();
    }

    group.factor();
    const Eigen::VectorXd x = group.solve();
    if (group.singular() || !x.allFinite()) {
        std::fprintf(stderr, "FALHOU: grupo com amp-ops e bloco fracamente aterrado foi dado como singular (rcond=%.3g)\n",
                     group.lastReciprocalConditionEstimate());
        return 1;
    }
    for (const Summer& s : summers) {
        const double expected = idealSummerOutput(s.inputVolts, railVolts);
        const double actual = x[map.at(s.out)];
        // Ganho finito 1e4 com beta = 1/3: erro relativo ~3/1e4.
        if (std::abs(actual - expected) > 2e-3) {
            std::fprintf(stderr, "FALHOU: saída %s deveria ser ~%.4f V, deu %.6f V\n", s.out.c_str(), expected, actual);
            return 1;
        }
    }
    if (std::abs(x[map.at("rail")] - railVolts) > 1e-6) {
        std::fprintf(stderr, "FALHOU: trilho deveria ser %.2f V, deu %.6f V\n", railVolts, x[map.at("rail")]);
        return 1;
    }

    // Mudança de região de um amp-op (linear -> saturado) entra pela atualização de posto baixo, que
    // usa a mesma escala de linha/coluna: a solução tem de continuar exata.
    ComponentMatrixView saturated(group, map, opampOwnerA, 10U);
    saturated.addControlledVoltageSource(pin("outA"), pin("gnd"), pin("minusA"), 0.0, 5.0, kOutImpedance);
    saturated.addConductanceToGround(pin("gnd"), 1e-9);
    saturated.addConductanceToGround(pin("minusA"), 1e-9);
    saturated.commit();
    group.factor();
    const Eigen::VectorXd y = group.solve();
    if (group.singular() || !y.allFinite() || std::abs(y[map.at("outA")] - 5.0) > 1e-6 ||
        std::abs(y[map.at("outB")] - idealSummerOutput(0.2, railVolts)) > 2e-3) {
        std::fprintf(stderr, "FALHOU: depois da saturação outA=%.6f (esperado 5) outB=%.6f\n",
                     y[map.at("outA")], y[map.at("outB")]);
        return 1;
    }

    std::printf("OK: amp-ops no mesmo grupo de um bloco fracamente aterrado resolvem (rcond=%.3g).\n",
                group.lastReciprocalConditionEstimate());
    return 0;
}
