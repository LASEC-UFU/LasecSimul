// Os grupos de acoplamento entre MCUs (SimulationSession::computeMcuCouplingUnlocked): no lockstep, um MCU só espera os
// outros do seu grupo. Dois MCUs que o circuito não liga andam cada um no seu ritmo; um terra em comum não os liga (é
// referência); um componente entre pinos dos dois, sim; um túnel de sinal (liga portas pelo nome) junta todos.
#include <cstdio>
#include <filesystem>
#include <memory>
#include "components/connectors/SignalTunnel.hpp"
#include "components/other/Ground.hpp"
#include "components/passive/Resistor.hpp"
#include "mcu/McuComponent.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "plugins/PluginRuntime.hpp"
#include "session/SimulationSession.hpp"

using namespace lasecsimul;
using namespace lasecsimul::session;
using registry::ComponentParams;

namespace {
int failures = 0;
void check(bool ok, const char* label) {
    if (ok) std::printf("OK: %s\n", label);
    else {
        std::fprintf(stderr, "FALHOU: %s\n", label);
        failures++;
    }
}
} // namespace

int main() {
#ifndef ESP32_ADAPTER_DLL_PATH
#error "ESP32_ADAPTER_DLL_PATH precisa ser definido pelo CMakeLists (caminho do adapter.dll real)"
#endif
    const std::filesystem::path dllPath = ESP32_ADAPTER_DLL_PATH;
    if (!std::filesystem::exists(dllPath)) {
        std::fprintf(stderr, "PULADO: %s nao existe -- rode 'npm run build:mcu-adapters'.\n", dllPath.string().c_str());
        return 0;
    }
    plugins::GlobalPluginCache cache;
    cache.setActiveMcuModule("espressif.esp32", cache.loader().loadMcuPlugin(dllPath));

    SimulationSession session(cache);
    session.registerKnownMcuTypes();
    session.components().registerFactory("mcu.esp32", [&session](const ComponentParams&) {
        return std::make_unique<mcu::McuComponent>(session.mcus().create("espressif.esp32"), session.scheduler());
    });
    session.components().registerFactory("other.ground", [](const ComponentParams&) {
        return std::make_unique<components::Ground>(Pin{"pin"});
    });
    session.components().registerFactory("passive.resistor", [](const ComponentParams&) {
        return std::make_unique<components::Resistor>(std::array<Pin, 2>{Pin{"p1"}, Pin{"p2"}}, 1000.0);
    });
    session.components().registerFactory("connectors.signal_tunnel", [](const ComponentParams& p) {
        return std::make_unique<components::SignalTunnel>(p);
    });

    const uint32_t a = session.addComponent("mcu.esp32", {}), b = session.addComponent("mcu.esp32", {});
    const auto same = [&] { return session.mcuCouplingGroupForTesting(a) == session.mcuCouplingGroupForTesting(b); };
    check(!same(), "dois MCUs sem fio entre eles: grupos separados");

    const uint32_t ground = session.addComponent("other.ground", {});
    const uint32_t pullA = session.addComponent("passive.resistor", {}), pullB = session.addComponent("passive.resistor", {});
    session.connectWire(a, "GPIO4", pullA, "p1");
    session.connectWire(pullA, "p2", ground, "pin");
    session.connectWire(b, "GPIO4", pullB, "p1");
    session.connectWire(pullB, "p2", ground, "pin");
    check(!same(), "um resistor de cada um ao mesmo terra: o terra e' referencia, continuam separados");

    const uint32_t link = session.addComponent("passive.resistor", {});
    session.connectWire(a, "GPIO5", link, "p1");
    session.connectWire(link, "p2", b, "GPIO5");
    check(same(), "um resistor entre um pino de cada: o mesmo grupo");

    session.disconnectWire(link, "p2", b, "GPIO5");
    check(!same(), "sem esse fio, separados de novo");

    session.addComponent("connectors.signal_tunnel", {});
    check(same(), "com um tunel de sinal (liga pelo nome), todos juntos");

    std::printf("%s\n", failures ? "mcu_coupling: FALHOU" : "mcu_coupling: OK");
    return failures ? 1 : 0;
}
