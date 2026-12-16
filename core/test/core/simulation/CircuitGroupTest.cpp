#include <Eigen/Dense>
#include <cmath>
#include <cstdio>
#include <string>
#include <unordered_map>
#include "simulation/CircuitGroup.hpp"
#include "simulation/ComponentMatrixView.hpp"

using namespace lasecsimul;
using namespace lasecsimul::simulation;

namespace {

bool nearlyEqual(double a, double b, double eps = 1e-6) { return std::abs(a - b) < eps; }

/* Grupos de um e dois nós resolvidos por conta direta (CircuitGroup::tryDirect): um pino de MCU que troca de modo, a fonte
 * que muda e um capacitor cujo C/dt muda, em magnitudes de 1e-9 a 1e9 S, sempre contra a resolução do sistema montado aqui.
 * E o que não é para ela: o bloco flutuante (a diferença certa, com uma referência), o nó vazio (0 V) e o nó vazio com
 * corrente (singular). */
int directScenario() {
    const std::unordered_map<std::string, uint32_t> map{{"a", 0U}, {"b", 1U}};
    const Pin a{"a"}, b{"b"};
    uint64_t random = 12345;
    const auto next = [&random] { random = random * 6364136223846793005ull + 1442695040888963407ull; return static_cast<double>(random >> 33) / 2147483648.0; };
    const auto magnitude = [&next] { return std::pow(10.0, -9.0 + 18.0 * next()); };
    for (int nodes = 1; nodes <= 2; ++nodes) {
        CircuitGroup group(nodes == 1 ? std::vector<uint32_t>{7} : std::vector<uint32_t>{7, 9});
        for (int step = 0; step < 4000; ++step) {
            const double ga = magnitude(), gb = magnitude(), between = nodes == 2 && step % 3 != 0 ? std::min(magnitude(), 1e5 * std::max(ga, gb)) : 0.0;
            const double ia = ga * 3.3 * next(), ib = gb * 5.0 * (next() - 0.5);
            ComponentMatrixView stamp(group, map, 1U);
            stamp.addConductanceToGround(a, ga);
            stamp.addCurrentToGround(a, ia);
            if (nodes == 2) {
                stamp.addConductanceToGround(b, gb);
                stamp.addCurrentToGround(b, ib);
                if (between != 0.0) stamp.addConductance(a, b, between);
            }
            stamp.commit();
            group.factor();
            const Eigen::VectorXd x = group.solve();
            // A solução exata, em long double: os dois nós e a ponte entre eles.
            long double va = static_cast<long double>(ia) / ga, vb = 0;
            if (nodes == 2) {
                const long double g = between, sa = ga + g, sb = gb + g, det = static_cast<long double>(ga) * gb + g * ga + g * gb;
                va = (ia * sb + g * ib) / det;
                vb = (ib * sa + g * ia) / det;
            }
            // Com a ponte mais forte que os caminhos para o terra o sistema é mal condicionado (cond ~ ponte/terra, aqui até
            // 1e5; muito acima disso quem resolve é o caminho geral): o erro admitido acompanha, como o de qualquer LU.
            const double condition = std::max(1.0, between / std::max(ga, gb));
            const double scale = std::max({1.0, std::abs(static_cast<double>(va)), std::abs(static_cast<double>(vb))});
            const double error = std::max(std::abs(x[0] - static_cast<double>(va)), nodes == 2 ? std::abs(x[1] - static_cast<double>(vb)) : 0.0);
            if (group.singular() || !(error <= 1e-13 * condition * scale + 1e-9 * scale)) {
                std::fprintf(stderr, "FALHOU: %d no(s), passo %d: erro %.3g V (ga=%.3g gb=%.3g ponte=%.3g)\n", nodes, step, error, ga, gb, between);
                return 1;
            }
        }
    }
    // Uma bateria de 1 A em 1 S sem terra nenhum: 1 V entre os nós, e um deles é a referência.
    CircuitGroup floating({0U, 1U});
    ComponentMatrixView loop(floating, map, 1U);
    loop.addConductance(a, b, 1.0);
    loop.addCurrent(a, b, 1.0);
    loop.commit();
    floating.factor();
    const Eigen::VectorXd f = floating.solve();
    if (floating.singular() || !nearlyEqual(f[1] - f[0], 1.0)) {
        std::fprintf(stderr, "FALHOU: bloco flutuante de dois nos: %.9f e %.9f V\n", f[0], f[1]);
        return 1;
    }
    for (const double current : {0.0, 1.0}) { // ninguém ligado; e com corrente sem caminho
        CircuitGroup empty({0U});
        ComponentMatrixView only(empty, map, 1U);
        only.addCurrentToGround(a, current);
        only.commit();
        empty.factor();
        const Eigen::VectorXd e = empty.solve();
        if (empty.singular() != (current != 0.0) || e[0] != 0.0) {
            std::fprintf(stderr, "FALHOU: no vazio com %.0f A: singular=%d, %.9f V\n", current, empty.singular() ? 1 : 0, e[0]);
            return 1;
        }
    }
    return 0;
}

/* Atualizações de posto baixo (CircuitGroup::tryLowRankUpdate) num grupo como o de uma placa com MCU: uma cadeia de
 * `nodes` nós, um capacitor cujo C/dt muda a cada passo e dois "pinos" que trocam de modo (dirigido 0,025 S a 3,3 V
 * ou solto 1e-7 S). Confere cada solução contra a resolução direta do sistema montado aqui, e que um pino parado
 * fora da base (uma linha parada só) acaba absorvido por uma base nova em vez de pesar para sempre. Acima de 96
 * nós o grupo usa a base esparsa (colunas de B_base⁻¹ guardadas); abaixo, a densa. */
int lowRankScenario(int nodes) {
    std::vector<uint32_t> indices;
    std::unordered_map<std::string, uint32_t> map;
    for (int i = 0; i < nodes; ++i) {
        indices.push_back(static_cast<uint32_t>(i));
        map["n" + std::to_string(i)] = static_cast<uint32_t>(i);
    }
    CircuitGroup group(indices);
    const auto pin = [](int i) { return Pin{"n" + std::to_string(i)}; };
    Eigen::MatrixXd fixedA = Eigen::MatrixXd::Zero(nodes, nodes);
    Eigen::VectorXd fixedB = Eigen::VectorXd::Zero(nodes);
    {
        ComponentMatrixView chain(group, map, 1U);
        for (int i = 0; i + 1 < nodes; ++i) {
            chain.addConductance(pin(i), pin(i + 1), 1e-3);
            fixedA(i, i) += 1e-3; fixedA(i + 1, i + 1) += 1e-3; fixedA(i, i + 1) -= 1e-3; fixedA(i + 1, i) -= 1e-3;
        }
        for (int i = 0; i < nodes; ++i) { chain.addConductanceToGround(pin(i), 1e-4); fixedA(i, i) += 1e-4; }
        chain.addCurrentToGround(pin(0), 1e-3);
        fixedB(0) += 1e-3;
        chain.commit();
    }
    const int capNode = nodes / 2, pinA = nodes / 10, pinB = nodes / 5;
    double capG = 0.0;
    bool drivenA = true, drivenB = true;
    const auto stampCap = [&](double g) {
        ComponentMatrixView cap(group, map, 2U);
        cap.addConductanceToGround(pin(capNode), g);
        cap.addCurrentToGround(pin(capNode), g * 1.0); // carregado a 1 V
        cap.commit();
        capG = g;
    };
    const auto stampPin = [&](uint32_t owner, int node, bool driven) {
        ComponentMatrixView p(group, map, owner);
        const double g = driven ? 0.025 : 1e-7;
        p.addConductanceToGround(pin(node), g);
        if (driven) p.addCurrentToGround(pin(node), g * 3.3);
        p.commit();
    };
    const auto check = [&](int step) {
        Eigen::MatrixXd a = fixedA;
        Eigen::VectorXd b = fixedB;
        a(capNode, capNode) += capG; b(capNode) += capG;
        a(pinA, pinA) += drivenA ? 0.025 : 1e-7; if (drivenA) b(pinA) += 0.025 * 3.3;
        a(pinB, pinB) += drivenB ? 0.025 : 1e-7; if (drivenB) b(pinB) += 0.025 * 3.3;
        const Eigen::VectorXd expected = a.fullPivLu().solve(b);
        group.factor();
        const Eigen::VectorXd x = group.solve();
        const double error = (x.head(nodes) - expected).lpNorm<Eigen::Infinity>();
        if (group.singular() || !x.allFinite() || !(error <= 1e-9 * std::max(1.0, expected.lpNorm<Eigen::Infinity>()))) {
            std::fprintf(stderr, "FALHOU (%d nos): passo %d, solucao difere da direta em %.3g\n", nodes, step, error);
            return false;
        }
        return true;
    };

    stampCap(1e-3);
    stampPin(3U, pinA, true);
    stampPin(4U, pinB, true);
    if (!check(0)) return 1;
    uint64_t fullAtStale = 0;
    for (int step = 1; step <= 2000; ++step) {
        stampCap(step % 2 ? 2e-3 : 1e-3); // toca a linha do capacitor todo passo
        if (step == 5) { drivenA = false; stampPin(3U, pinA, false); } // muda de modo uma vez e fica
        if (step == 6) fullAtStale = group.fullFactorizationCount();
        if (step == 1000) { drivenA = true; stampPin(3U, pinA, true); }   // volta ao que a base tinha (ou nao)
        if (step == 1200) { drivenB = false; stampPin(4U, pinB, false); }
        if (step == 1500) group.admittance()(capNode, capNode) += 0.0;    // escrita sem rastreio: compara tudo
        const bool verify = step % 7 == 0 || step < 12 || (step > 995 && step < 1010) || (step > 1495 && step < 1510);
        if (verify && !check(step)) return 1;
        if (!verify) {
            group.factor();
            group.solve();
        }
        if (step == 700 && group.fullFactorizationCount() == fullAtStale) {
            std::fprintf(stderr, "FALHOU (%d nos): um pino parado fora da base pesou 700 atualizacoes sem base nova\n", nodes);
            return 1;
        }
    }
    if (group.lowRankUpdateCount() < 1500) {
        std::fprintf(stderr, "FALHOU (%d nos): so' %llu atualizacoes de posto baixo (refatorou demais)\n", nodes,
                     static_cast<unsigned long long>(group.lowRankUpdateCount()));
        return 1;
    }
    return 0;
}

} // namespace

int main() {
    CircuitGroup group({0, 1});

    const std::unordered_map<std::string, uint32_t> map{{"n", 0}, {"g", 1}};
    const Pin n{"n"};
    const Pin g{"g"};

    ComponentMatrixView passive(group, map, 1U);
    passive.addConductance(n, g, 1.0);
    passive.addConductanceToGround(g, 1e9);
    passive.commit();

    ComponentMatrixView current1(group, map, 2U);
    current1.addCurrent(n, g, 2.0);
    current1.commit();

    group.factor();
    const Eigen::VectorXd first = group.solve();
    if (group.singular() || !first.allFinite() || !nearlyEqual(first[0], -2.0, 1e-6)) {
        std::fprintf(stderr, "FALHOU: solve inicial deveria dar Vn ~= -2V, deu %.9f\n", first[0]);
        return 1;
    }

    ComponentMatrixView current2(group, map, 2U);
    current2.addCurrent(n, g, 3.0);
    current2.commit();

    if (group.admittanceChanged()) {
        std::fprintf(stderr, "FALHOU: trocar apenas fonte de corrente invalidou a fatoracao\n");
        return 1;
    }
    if (!group.currentChanged()) {
        std::fprintf(stderr, "FALHOU: trocar fonte de corrente nao marcou RHS como dirty\n");
        return 1;
    }

    const Eigen::VectorXd second = group.solve();
    if (group.singular() || !second.allFinite() || !nearlyEqual(second[0], -3.0, 1e-6)) {
        std::fprintf(stderr, "FALHOU: solve com RHS novo deveria dar Vn ~= -3V, deu %.9f\n", second[0]);
        return 1;
    }

    if (directScenario() != 0) return 1;
    for (const int nodes : {40, 120})
        if (lowRankScenario(nodes) != 0) return 1;

    std::printf("OK: CircuitGroup substitui stamps e preserva cache quando so RHS muda; atualizacoes de posto baixo exatas.\n");
    return 0;
}
