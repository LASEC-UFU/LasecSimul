// Rede do ESP32 com firmware real: DHCP, DNS e um GET HTTP na internet pelo PC, sem administrador.
// LASECSIMUL_TEST_WIFI_FIRMWARE (merged.bin de vnext_prototype/guest_wifi) usa o Wi-Fi transparente, o
// caminho de qualquer WiFi.begin(); LASECSIMUL_TEST_OPENETH_FIRMWARE usa o OpenETH (legado).
// LASECSIMUL_NETWORK_MODE=lab-router usa o gateway do laboratorio, e LASECSIMUL_TEST_HOLD_SECONDS mantem o
// ESP32 ligado depois do GET, para outro programa falar com ele (scripts/test-lab-network-linux.sh).
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <variant>

#include "mcu/McuComponent.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "plugins/PluginRuntime.hpp"
#include "session/SimulationSession.hpp"

using namespace lasecsimul;
using namespace lasecsimul::session;

namespace {

void setEnvironment(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value);
#else
    setenv(name, value, 1);
#endif
}

std::string decodeHex(const std::string& hex) {
    std::string text;
    text.reserve(hex.size() / 2);
    for (size_t i = 0; i + 1 < hex.size(); i += 2) {
        try {
            text.push_back(static_cast<char>(std::stoul(hex.substr(i, 2), nullptr, 16)));
        } catch (const std::exception&) {
            break;
        }
    }
    return text;
}

} // namespace

int main() {
#ifndef QEMU_REAL_BINARY_PATH
#error "QEMU_REAL_BINARY_PATH precisa ser definido pelo CMakeLists"
#endif
#ifndef ESP32_ADAPTER_DLL_PATH
#error "ESP32_ADAPTER_DLL_PATH precisa ser definido pelo CMakeLists"
#endif
    const char* firmwareEnv = std::getenv("LASECSIMUL_TEST_WIFI_FIRMWARE");
    const bool wifi = firmwareEnv && *firmwareEnv;
    if (!wifi) firmwareEnv = std::getenv("LASECSIMUL_TEST_OPENETH_FIRMWARE");
    if (!firmwareEnv || !*firmwareEnv) {
        std::puts("PULADO: defina LASECSIMUL_TEST_WIFI_FIRMWARE ou LASECSIMUL_TEST_OPENETH_FIRMWARE com a imagem flash ESP32 de 4 MiB.");
        return 0;
    }

    const std::filesystem::path firmware = std::filesystem::u8path(firmwareEnv);
    const char* qemuEnv = std::getenv("LASECSIMUL_TEST_QEMU_BINARY");
    const std::filesystem::path qemu = qemuEnv && *qemuEnv
        ? std::filesystem::u8path(qemuEnv)
        : std::filesystem::path(QEMU_REAL_BINARY_PATH);
    // LASECSIMUL_TEST_CHIP=esp32s3: o mesmo teste noutro chip da familia (o firmware tem de ser dele).
    const char* chipEnv = std::getenv("LASECSIMUL_TEST_CHIP");
    const bool s3 = chipEnv && std::string(chipEnv) == "esp32s3";
    const std::string chipId = s3 ? "espressif.esp32s3" : "espressif.esp32";
    const std::filesystem::path adapterDll = s3 ? ESP32S3_ADAPTER_DLL_PATH : ESP32_ADAPTER_DLL_PATH;
    if (!std::filesystem::exists(firmware) || !std::filesystem::exists(qemu) ||
        !std::filesystem::exists(adapterDll)) {
        std::fprintf(stderr, "FALHOU: firmware, QEMU ou adapter ESP32 ausente.\n");
        return 1;
    }

    if (!std::getenv("LASECSIMUL_NETWORK_MODE")) setEnvironment("LASECSIMUL_NETWORK_MODE", "isolated");
    setEnvironment("LASECSIMUL_NETWORK_FRONTEND", wifi ? "wifi" : "openeth");
    setEnvironment("LASECSIMUL_MCU_TRANSPORT", "VNEXT_B");

    plugins::GlobalPluginCache cache;
    auto module = cache.loader().loadMcuPlugin(adapterDll);
    cache.setActiveMcuModule(chipId, module);

    SimulationSession session(cache);
    session.registerKnownMcuTypes();
    mcu::McuComponent* esp32 = nullptr;
    session.components().registerFactory("test.esp32.openeth", [&session, &esp32, &chipId](const registry::ComponentParams&) {
        auto component = std::make_unique<mcu::McuComponent>(
            session.mcus().create(chipId), session.scheduler());
        esp32 = component.get();
        return component;
    });
    const uint32_t mcuIndex = session.addComponent("test.esp32.openeth", {});

    session.scheduler().setRealTimeRate(1.0);
    session.beginExecutionIfNeeded();
    session.scheduler().start();
    try {
        const std::string arena = "lasecsimul-openeth-network-" +
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        session.loadMcuFirmware(mcuIndex, firmware, arena, qemu.string());
    } catch (const std::exception& error) {
        std::fprintf(stderr, "FALHOU: iniciar firmware guest: %s\n", error.what());
        session.stopSimulation();
        return 1;
    }

    std::string uartHex;
    std::string uartText;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(90);
    while (std::chrono::steady_clock::now() < deadline && esp32 && esp32->firmwareRunning()) {
        const auto drained = session.propertyValueOf(mcuIndex, "uart0_tx_monitor_hex");
        if (drained && std::holds_alternative<std::string>(*drained)) {
            uartHex += std::get<std::string>(*drained);
            uartText = decodeHex(uartHex);
            // A linha do HTTP e' a ultima que o firmware escreve, e chega aos pedacos.
            const size_t httpLine = uartText.find("HTTP: ");
            if (httpLine != std::string::npos && uartText.find('\n', httpLine) != std::string::npos) break;
            if (uartText.find("Guru Meditation Error") != std::string::npos ||
                uartText.find("assert failed") != std::string::npos) {
                break;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    const auto finalDrain = session.propertyValueOf(mcuIndex, "uart0_tx_monitor_hex");
    if (finalDrain && std::holds_alternative<std::string>(*finalDrain)) {
        uartHex += std::get<std::string>(*finalDrain);
        uartText = decodeHex(uartHex);
    }
    if (const char* hold = std::getenv("LASECSIMUL_TEST_HOLD_SECONDS")) {
        std::printf("%s\nESP32 ligado por mais %s s\n", uartText.c_str(), hold);
        std::fflush(stdout);
        std::this_thread::sleep_for(std::chrono::seconds(std::atoi(hold)));
    }
    const bool firmwareAlive = esp32 && esp32->firmwareRunning();
    const std::string qemuLogs = esp32 ? esp32->qemuLogs() : std::string{};
    session.stopSimulation();

    const bool dhcp = uartText.find("DHCP: ip=") != std::string::npos;
    const bool dns = uartText.find("DNS: example.com ->") != std::string::npos;
    const bool http = uartText.find("HTTP: HTTP/1.1 200") != std::string::npos ||
                      uartText.find("HTTP: HTTP/1.0 200") != std::string::npos;
    // A lista de redes (so' o firmware do Wi-Fi a imprime): a do simulador antes de conectar, e a pedida depois.
    const size_t connectedScan = uartText.find("SCAN conectado:");
    const bool scan = !wifi || (uartText.find("SCAN: 1 rede(s): LasecSimul/1") != std::string::npos &&
                                connectedScan != std::string::npos &&
                                uartText.find("rede-que-nao-existe/", connectedScan) != std::string::npos);
    const std::string model = wifi ? "esp32_wifi" : "open_eth";
    const bool selectedModel = qemuLogs.find("model=" + model) != std::string::npos;
    const std::string uartExcerpt = uartText.substr(0, std::min<size_t>(uartText.size(), 12000));
    std::printf("UART0 guest output (%zu bytes, first %zu shown):\n%s\n",
        uartText.size(), uartExcerpt.size(), uartExcerpt.c_str());
    std::printf("Network guest results: frontend=%s firmware_alive=%s SCAN=%s DHCP=%s DNS=%s HTTP=%s\n",
        selectedModel ? model.c_str() : "unexpected",
        firmwareAlive ? "yes" : "no", scan ? "PASS" : "FAIL", dhcp ? "PASS" : "FAIL",
        dns ? "PASS" : "FAIL", http ? "PASS" : "FAIL");
    if (!(selectedModel && firmwareAlive && scan && dhcp && dns && http)) {
        const std::string logExcerpt = qemuLogs.substr(qemuLogs.size() > 8000 ? qemuLogs.size() - 8000 : 0);
        std::fprintf(stderr, "QEMU logs (last %zu bytes):\n%s\n", logExcerpt.size(), logExcerpt.c_str());
        return 1;
    }
    return 0;
}
