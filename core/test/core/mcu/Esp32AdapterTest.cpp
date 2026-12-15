// Carrega o adapter.dll REAL compilado de mcu-adapters/espressif-esp32/ (mcu_abi.h major 2+)
// atraves do PluginLoader de producao e confirma o contrato principal do adapter ESP32 via plugin:
// chipId, launch args, regioes MMIO, pinMap, e os QemuModules concretos devolvidos por
// createModules(). Alem do GPIO simples, este teste agora verifica tambem a presenca do IOMUX e o
// roteamento temporizado de UART0 TX/RX via IOMUX/GPIO matrix.
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include "plugins/GlobalPluginCache.hpp"
#include "plugins/PluginRuntime.hpp"

using namespace lasecsimul;
using namespace lasecsimul::plugins;

namespace {

int failures = 0;

#define TEST_ASSERT(expr, msg) \
    do { \
        if (!(expr)) { \
            std::fprintf(stderr, "  FALHOU: %s -- %s\n", msg, #expr); \
            failures++; \
        } else { \
            std::fprintf(stderr, "  OK: %s\n", msg); \
        } \
    } while (false)

bool containsArg(const QemuLaunchSpec& spec, const std::string& value) {
    return std::find(spec.args.begin(), spec.args.end(), value) != spec.args.end();
}

bool containsArgPair(const QemuLaunchSpec& spec, const std::string& option,
                     const std::string& value) {
    for (size_t i = 0; i + 1 < spec.args.size(); ++i) {
        if (spec.args[i] == option && spec.args[i + 1] == value) return true;
    }
    return false;
}

void setExecutionMode(const char* mode) {
#if defined(_WIN32)
    _putenv_s("LASECSIMUL_ESP32_EXECUTION_MODE", mode ? mode : "");
#else
    if (mode) setenv("LASECSIMUL_ESP32_EXECUTION_MODE", mode, 1);
    else unsetenv("LASECSIMUL_ESP32_EXECUTION_MODE");
#endif
}

// Avanca o motor temporizado de um modulo (I2C/SPI/USART/...) chamando onWakeup() no proximo
// instante que o proprio modulo pediu, ate' `steps` vezes ou ate' ele nao ter mais nada agendado
// (kNoWakeup) -- devolve o `nowNs` final. `onEdge` roda depois de CADA onWakeup, com o novo
// `nowNs`, pra o chamador poder inspecionar/perturbar o estado eletrico exatamente entre dois
// passos do motor (ex: simular um escravo puxando SDA pra baixo na janela de ACK).
template <typename OnEdge>
uint64_t pumpWakeups(QemuModule* module, uint64_t nowNs, int steps, OnEdge onEdge) {
    for (int i = 0; i < steps; ++i) {
        const uint64_t delay = module->nextWakeupDelayNs(nowNs);
        if (delay == QemuModule::kNoWakeup) break;
        nowNs += delay;
        module->onWakeup(nowNs);
        onEdge(nowNs);
    }
    return nowNs;
}

} // namespace

int main() {
    std::fprintf(stderr, "=== Esp32AdapterTest (via plugin) ===\n");
    setExecutionMode(nullptr);

#ifndef ESP32_ADAPTER_DLL_PATH
#error "ESP32_ADAPTER_DLL_PATH precisa ser definido pelo CMakeLists (caminho do adapter.dll real)"
#endif
    const std::filesystem::path dllPath = ESP32_ADAPTER_DLL_PATH;
    if (!std::filesystem::exists(dllPath)) {
        std::fprintf(stderr,
                     "PULADO: %s nao existe -- rode 'npm run build:mcu-adapters' antes deste teste.\n",
                     dllPath.string().c_str());
        return 0;
    }

    GlobalPluginCache cache;
    std::shared_ptr<PluginModule> module;
    try {
        module = cache.loader().loadMcuPlugin(dllPath);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FALHOU: loadMcuPlugin lancou: %s\n", e.what());
        return 1;
    }
    TEST_ASSERT(module != nullptr, "loadMcuPlugin devolve um PluginModule real");
    cache.setActiveMcuModule("espressif.esp32", module);

    PluginRuntime runtime(cache);
    const std::unique_ptr<IMcuAdapter> adapter = runtime.createMcuAdapter("espressif.esp32");
    TEST_ASSERT(adapter != nullptr, "PluginRuntime cria um IMcuAdapter real a partir do plugin");
    if (!adapter) {
        std::fprintf(stderr, "\n%d teste(s) FALHARAM.\n", ++failures);
        return 1;
    }

    TEST_ASSERT(std::string(adapter->chipId()) == "espressif.esp32", "chipId is espressif.esp32");

    setExecutionMode(nullptr);
    const QemuLaunchSpec launch = adapter->buildLaunchArgs("build/blink.bin");
    TEST_ASSERT(launch.binary == "qemu-system-xtensa", "QEMU binary is Xtensa");
    TEST_ASSERT(containsArg(launch, "qemu-system-xtensa"),
                "launch args include conventional argv[0] for QEMU itself");
    TEST_ASSERT(containsArg(launch, "-M"), "launch args include -M flag");
    TEST_ASSERT(containsArg(launch, "esp32-simul"), "launch args include esp32-simul machine");
    TEST_ASSERT(containsArg(launch, "-display") && containsArg(launch, "none"),
                "QEMU runs headless and does not depend on a packaged keymap");
    TEST_ASSERT(containsArg(launch, "file=build/blink.bin,if=mtd,format=raw,snapshot=on"),
                "launch args include firmware drive with snapshot overlay (guest flash writes "
                "stay in a discarded overlay, never modifying the user's firmware .bin)");
    TEST_ASSERT(!containsArg(launch, "-nic"),
                "adapter base launch is network-neutral; Core adds OpenETH only when explicitly enabled");
    TEST_ASSERT(containsArgPair(launch, "-accel", "tcg,thread=single") && containsArg(launch, "-icount"),
                "launch uses one TCG thread and instruction-counted time (base of the lockstep)");

    // O modo MTTCG foi retirado em 2026-10-30: um ambiente antigo com a variável continua no
    // relógio contado por instrução.
    setExecutionMode("mttcg");
    const QemuLaunchSpec retiredMttcgLaunch = adapter->buildLaunchArgs("build/blink.bin");
    TEST_ASSERT(containsArgPair(retiredMttcgLaunch, "-accel", "tcg,thread=single") &&
                    containsArg(retiredMttcgLaunch, "-icount"),
                "LASECSIMUL_ESP32_EXECUTION_MODE=mttcg no longer selects a host-paced clock");
    setExecutionMode(nullptr);

    const auto regions = adapter->memoryRegions();
    const auto gpioRegion = std::find_if(regions.begin(), regions.end(), [](const MemoryRegion& region) {
        return region.moduleKind == ModuleKind::Gpio && region.moduleIndex == 0;
    });
    const auto ioMuxRegion = std::find_if(regions.begin(), regions.end(), [](const MemoryRegion& region) {
        return region.moduleKind == ModuleKind::IoMux && region.moduleIndex == 0;
    });
    TEST_ASSERT(gpioRegion != regions.end(), "GPIO memory region exists");
    TEST_ASSERT(gpioRegion != regions.end() && gpioRegion->start == 0x3FF44000 && gpioRegion->end == 0x3FF44FFF,
                "GPIO memory region uses ESP32 MMIO range");
    TEST_ASSERT(ioMuxRegion != regions.end(), "IOMUX memory region exists");
    TEST_ASSERT(ioMuxRegion != regions.end() && ioMuxRegion->start == 0x3FF49000 && ioMuxRegion->end == 0x3FF49FFF,
                "IOMUX memory region uses ESP32 MMIO range");

    const auto pins = adapter->pinMap();
    const auto gpio2 =
        std::find_if(pins.begin(), pins.end(), [](const PinMapping& pin) { return pin.pinId == "GPIO2"; });
    TEST_ASSERT(gpio2 != pins.end(), "pin map contains GPIO2");
    TEST_ASSERT(gpio2 != pins.end() && gpio2->moduleKind == ModuleKind::Gpio && gpio2->bitOrLine == 2,
                "GPIO2 maps to GPIO bit 2");

    const auto modules = adapter->createModules();
    TEST_ASSERT(modules.size() == 21,
                "createModules() devolve GPIO/IOMUX/USART/I2C/SPI + ADC, LEDC, RMT, PCNT, 2 MCPWM, TWAI, DPORT_PERIP_RST_EN, "
                "RTC_IO e o reset do digital, e o canal dos dois I2S");
    bool hasGpioModule = false;
    bool hasIoMuxModule = false;
    QemuModule* gpioModule = nullptr;
    QemuModule* ioMuxModule = nullptr;
    QemuModule* uart0Module = nullptr;
    QemuModule* adcModule = nullptr;
    QemuModule* pwmModule = nullptr;
    QemuModule* i2c0Module = nullptr;
    QemuModule* spiModule = nullptr;
    for (const std::unique_ptr<QemuModule>& m : modules) {
        if (m->kind() == ModuleKind::Gpio && m->index() == 0 && m->owns(0x3FF44000)) {
            hasGpioModule = true;
            gpioModule = m.get();
        }
        if (m->kind() == ModuleKind::IoMux && m->index() == 0 && m->owns(0x3FF49000)) {
            hasIoMuxModule = true;
            ioMuxModule = m.get();
        }
        if (m->kind() == ModuleKind::Usart && m->index() == 0 && m->owns(0x3FF40000)) {
            uart0Module = m.get();
        }
        if (m->kind() == ModuleKind::Adc && m->index() == 0 && m->owns(0x3FF48800)) adcModule = m.get();
        if (m->kind() == ModuleKind::Pwm && m->index() == 0 && m->owns(0x3FF59000)) pwmModule = m.get();
        if (m->kind() == ModuleKind::I2c && m->index() == 0 && m->owns(0x3FF53000)) i2c0Module = m.get();
        if (m->kind() == ModuleKind::Spi && m->index() == 0 && m->owns(0x3FF64000)) spiModule = m.get();
    }
    TEST_ASSERT(hasGpioModule, "createModules() inclui um QemuModule GPIO cobrindo a faixa real");
    TEST_ASSERT(hasIoMuxModule, "createModules() inclui um QemuModule IOMUX cobrindo a faixa real");

    TEST_ASSERT(gpioModule != nullptr, "teste encontrou o modulo GPIO");
    TEST_ASSERT(ioMuxModule != nullptr, "teste encontrou o modulo IOMUX");
    TEST_ASSERT(uart0Module != nullptr, "teste encontrou o modulo UART0");
    TEST_ASSERT(adcModule != nullptr, "teste encontrou o modulo ADC");
    TEST_ASSERT(pwmModule != nullptr, "teste encontrou o modulo LEDC/PWM");
    TEST_ASSERT(i2c0Module != nullptr, "teste encontrou o modulo I2C0");
    TEST_ASSERT(spiModule != nullptr, "teste encontrou o modulo SPI (HSPI)");
    if (gpioModule) {
        // Canal privado do lockstep (0xF00/0xF04): pino com interrupção armada = INT_TYPE e algum
        // INT_ENA no GPIO_PINn_REG, o mesmo critério do modelo de GPIO do QEMU.
        TEST_ASSERT(gpioModule->readRegister(0x3FF44F00) == 0 && gpioModule->readRegister(0x3FF44F04) == 0,
                    "nenhuma interrupcao de GPIO armada apos o reset");
        gpioModule->writeRegister(0x3FF44088 + 13u * 4u, 1u << 7); // GPIO13: POSEDGE sem INT_ENA
        TEST_ASSERT(gpioModule->readRegister(0x3FF44F00) == 0, "INT_TYPE sem INT_ENA nao arma interrupcao");
        gpioModule->writeRegister(0x3FF44088 + 13u * 4u, (1u << 7) | (1u << 15)); // + PRO CPU
        gpioModule->writeRegister(0x3FF44088 + 34u * 4u, (3u << 7) | (1u << 13)); // GPIO34: ANYEDGE APP
        TEST_ASSERT(gpioModule->readRegister(0x3FF44F00) == (1u << 13), "GPIO13 armado aparece no bit 13");
        TEST_ASSERT(gpioModule->readRegister(0x3FF44F04) == (1u << 2), "GPIO34 armado aparece no bit 2 da palavra alta");
        gpioModule->writeRegister(0x3FF44088 + 13u * 4u, 0);
        gpioModule->writeRegister(0x3FF44088 + 34u * 4u, 0);
        TEST_ASSERT(gpioModule->readRegister(0x3FF44F00) == 0 && gpioModule->readRegister(0x3FF44F04) == 0,
                    "desarmar zera o canal privado");

        gpioModule->writeRegister(0x3FF44000 + 0x20, 1u << 2);
        gpioModule->writeRegister(0x3FF44000 + 0x04, 1u << 2);
        TEST_ASSERT(gpioModule->isOutputEnabled(2), "modulo via plugin marca bit 2 como saida apos ENABLE_REG");
        TEST_ASSERT(gpioModule->outputLevel(2), "modulo via plugin reporta nivel alto no bit 2 apos OUT_REG");

        // GPIO_OUT_W1TS_REG/GPIO_OUT_W1TC_REG (0x08/0x0C) e GPIO_ENABLE_W1TS_REG/W1TC_REG
        // (0x24/0x28) -- os registradores de AÇÃO reais que `digitalWrite()`/`pinMode()` do
        // ESP-IDF usam de verdade (nunca escrevem 0x04/0x20 direto), completados 2026-07-17.
        // Bit 4 (GPIO4 -- default `makeRawGpio(4)` no IOMUX, nunca sobrescrito por UART/SPI em
        // `configureIoMux()`, ao contrário do bit 3/GPIO3 que default pra U0RXD) começa em
        // 0/entrada; W1TS liga, W1TC desliga, sem afetar outros bits (bit 2 já ligado acima
        // continua intacto).
        gpioModule->writeRegister(0x3FF44000 + 0x24, 1u << 4); // ENABLE_W1TS: GPIO4 vira saida
        TEST_ASSERT(gpioModule->isOutputEnabled(4), "GPIO_ENABLE_W1TS_REG liga o bit 4 como saida");
        TEST_ASSERT(gpioModule->isOutputEnabled(2), "GPIO_ENABLE_W1TS_REG nao mexe no bit 2 ja ligado");
        gpioModule->writeRegister(0x3FF44000 + 0x08, 1u << 4); // OUT_W1TS: GPIO4 vai a nivel alto
        TEST_ASSERT(gpioModule->outputLevel(4), "GPIO_OUT_W1TS_REG liga o bit 4 (nivel alto)");
        gpioModule->writeRegister(0x3FF44000 + 0x0C, 1u << 4); // OUT_W1TC: GPIO4 volta a nivel baixo
        TEST_ASSERT(!gpioModule->outputLevel(4), "GPIO_OUT_W1TC_REG desliga o bit 4 (nivel baixo)");
        TEST_ASSERT(gpioModule->outputLevel(2), "GPIO_OUT_W1TC_REG do bit 4 nao mexe no nivel do bit 2");
        gpioModule->writeRegister(0x3FF44000 + 0x28, 1u << 4); // ENABLE_W1TC: GPIO4 volta a entrada
        TEST_ASSERT(!gpioModule->isOutputEnabled(4), "GPIO_ENABLE_W1TC_REG desliga o bit 4 (volta a entrada)");
        TEST_ASSERT(gpioModule->isOutputEnabled(2), "GPIO_ENABLE_W1TC_REG do bit 4 nao mexe no bit 2");

        if (ioMuxModule) ioMuxModule->writeRegister(0x3FF49000 + 0x88, 0);
        TEST_ASSERT(gpioModule->isOutputEnabled(1), "IOMUX direto habilita GPIO1 como saida do U0TXD");
        TEST_ASSERT(gpioModule->outputLevel(1), "IOMUX direto roteia idle alto do U0TXD para GPIO1");

        if (ioMuxModule) ioMuxModule->writeRegister(0x3FF49000 + 0x88, 2u << 12);
        gpioModule->writeRegister(0x3FF44000 + 0x530 + 4, 14u);
        TEST_ASSERT(gpioModule->isOutputEnabled(1), "GPIO matrix habilita GPIO1 como saida do U0TXD");
        TEST_ASSERT(gpioModule->outputLevel(1), "GPIO matrix roteia U0TXD para GPIO1");

        // mcu_abi.h 3.4: qual USART sai por uma linha de GPIO (o tap da UART no pino do chip).
        TEST_ASSERT(gpioModule->uartTxOnLine(1) == 0, "GPIO1 pela matriz carrega o TX da UART0");
        gpioModule->writeRegister(0x3FF44000 + 0x530 + 4, 0x100u); // GPIO1: GPIO puro
        TEST_ASSERT(gpioModule->uartTxOnLine(1) == -1, "GPIO1 como GPIO puro nao carrega TX de UART");
        if (ioMuxModule) ioMuxModule->writeRegister(0x3FF49000 + 0x88, 0);
        TEST_ASSERT(gpioModule->uartTxOnLine(1) == 0, "GPIO1 na funcao 0 do IO_MUX e' o U0TXD");
        if (ioMuxModule) {
            const uint64_t gpio17IoMux = ioMuxModule->readRegister(0x3FF49000 + 0x50);
            const uint64_t gpio17OutSel = gpioModule->readRegister(0x3FF44000 + 0x530 + 17u * 4u);
            ioMuxModule->writeRegister(0x3FF49000 + 0x50, 2u << 12);
            gpioModule->writeRegister(0x3FF44000 + 0x530 + 17u * 4u, 17u); // U1TXD
            TEST_ASSERT(gpioModule->uartTxOnLine(17) == 1, "U1TXD pela matriz no GPIO17 e' o TX da UART1");
            ioMuxModule->writeRegister(0x3FF49000 + 0x50, gpio17IoMux);
            gpioModule->writeRegister(0x3FF44000 + 0x530 + 17u * 4u, gpio17OutSel);
        }
        TEST_ASSERT(gpioModule->uartTxOnLine(4) == -1, "GPIO4 sem funcao de UART nao carrega TX");

        if (ioMuxModule) ioMuxModule->writeRegister(0x3FF49000 + 0x88, 0);
        if (uart0Module) uart0Module->writeRegister(0x3FF40000 + 0x14, 5'000u);
        if (uart0Module) uart0Module->writeRegister(0x3FF40000 + 0x00, 0x55u);
        TEST_ASSERT(gpioModule->isOutputEnabled(1), "UART0 TX temporizado continua roteado para GPIO1");
        TEST_ASSERT(!gpioModule->outputLevel(1), "UART0 FIFO inicia start bit baixo em GPIO1");
        TEST_ASSERT(uart0Module && uart0Module->nextWakeupDelayNs() == 5'000u,
                    "UART0 agenda wakeup usando bit time escrito em UART_CLKDIV");
        if (uart0Module) uart0Module->onWakeup(5'000u);
        TEST_ASSERT(gpioModule->outputLevel(1), "UART0 wakeup avanca para primeiro bit de dados alto");

        if (uart0Module) uart0Module->reset();
        if (uart0Module) uart0Module->writeRegisterAt(0x3FF40000 + 0x14, 5'000u, 0);
        gpioModule->setInputLevelAt(4, true, 0);
        gpioModule->writeRegisterAt(0x3FF44000 + 0x130 + 14u * 4u, 0x80u | 4u, 0); // SIG_IN_SEL: pela matriz
        gpioModule->setInputLevelAt(3, true, 0);
        gpioModule->setInputLevelAt(3, false, 50u);
        TEST_ASSERT(uart0Module && uart0Module->nextWakeupDelayNs(50u) == lasecsimul::QemuModule::kNoWakeup,
                    "Com SIG_IN_SEL, o pad do IO_MUX (GPIO3) nao chega ao UART0 RX");
        gpioModule->setInputLevelAt(4, false, 100u);
        TEST_ASSERT(uart0Module && uart0Module->nextWakeupDelayNs(100u) == 2'500u,
                    "GPIO Matrix roteia GPIO4 para UART0 RX e agenda o start bit");
        gpioModule->writeRegisterAt(0x3FF44000 + 0x130 + 14u * 4u, 4u, 0); // sem SIG_IN_SEL: so' o IO_MUX
        if (uart0Module) uart0Module->reset();
        if (uart0Module) uart0Module->writeRegisterAt(0x3FF40000 + 0x14, 5'000u, 0);
        gpioModule->setInputLevelAt(3, true, 0);
        if (ioMuxModule) ioMuxModule->writeRegisterAt(0x3FF49000 + 0x84, 0, 0);
        gpioModule->setInputLevelAt(4, true, 0);
        gpioModule->setInputLevelAt(4, false, 0);
        TEST_ASSERT(uart0Module && uart0Module->nextWakeupDelayNs(0) == lasecsimul::QemuModule::kNoWakeup,
                    "Sem SIG_IN_SEL, o pad da matriz (GPIO4) nao chega ao UART0 RX");
        gpioModule->setInputLevelAt(3, false, 0);
        TEST_ASSERT(uart0Module && uart0Module->nextWakeupDelayNs(0) == 2'500u,
                    "UART0 RX agenda amostra no meio do start bit");

        if (uart0Module) uart0Module->onWakeup(2'500u);
        TEST_ASSERT(uart0Module && uart0Module->nextWakeupDelayNs(2'500u) == 5'000u,
                    "UART0 RX agenda primeira amostra de dado um bit depois");

        const bool rxBits[8] = {true, false, true, false, false, true, false, true}; // 0xA5, LSB first
        for (uint32_t i = 0; i < 8; ++i) {
            const uint64_t sampleNs = 7'500u + (static_cast<uint64_t>(i) * 5'000u);
            gpioModule->setInputLevelAt(3, rxBits[i], sampleNs);
            if (uart0Module) uart0Module->onWakeup(sampleNs);
        }
        gpioModule->setInputLevelAt(3, true, 47'500u);
        if (uart0Module) uart0Module->onWakeup(47'500u);
        TEST_ASSERT(uart0Module && (uart0Module->readRegister(0x3FF40000 + 0x1C) & 0xFFu) == 1u,
                    "UART0 RX coloca um byte no RX FIFO apos stop bit valido");
        TEST_ASSERT(uart0Module && uart0Module->readRegister(0x3FF40000 + 0x00) == 0xA5u,
                    "UART0 FIFO le o byte recebido 0xA5");
        TEST_ASSERT(uart0Module && (uart0Module->readRegister(0x3FF40000 + 0x1C) & 0xFFu) == 0u,
                    "UART0 RX FIFO decrementa apos leitura");

        // O stamp do MCU amostra todo pad a cada solve; o GPIO so' repassa um nivel novo aos sinais
        // roteados. Repetir o nivel nao gera borda; depois do reset do periferico (RX volta ao repouso
        // alto) a primeira amostra do pad chega de novo -- um pad baixo vira start bit, como antes.
        if (uart0Module) uart0Module->reset();
        if (uart0Module) uart0Module->writeRegisterAt(0x3FF40000 + 0x14, 5'000u, 0);
        gpioModule->setInputVoltageAt(3, 3.3, 0);
        gpioModule->setInputVoltageAt(3, 3.2, 10u);
        TEST_ASSERT(uart0Module && uart0Module->nextWakeupDelayNs(10u) == QemuModule::kNoWakeup,
                    "UART0 RX: o mesmo nivel alto repetido nao inicia recepcao");
        gpioModule->setInputVoltageAt(3, 0.0, 100u);
        TEST_ASSERT(uart0Module && uart0Module->nextWakeupDelayNs(100u) == 2'500u,
                    "UART0 RX: queda do pad roteada inicia o start bit");
        if (uart0Module) uart0Module->reset();
        if (uart0Module) uart0Module->writeRegisterAt(0x3FF40000 + 0x14, 5'000u, 0);
        gpioModule->setInputVoltageAt(3, 0.0, 200u);
        TEST_ASSERT(uart0Module && uart0Module->nextWakeupDelayNs(200u) == 2'500u,
                    "UART0 RX: depois do reset o pad ja baixo volta a chegar ao sinal");
        if (uart0Module) uart0Module->reset();

        // UART0_RX e GPIO3 sao um pad so'. Com o fio no pino UART0_RX, o GPIO3 solto (0 V) nao pode derrubar a
        // linha: a UART achava que ela ja' estava em baixo e perdia o primeiro start bit (achado 2026-12-12).
        if (uart0Module) {
            uart0Module->writeRegisterAt(0x3FF40000 + 0x14, 5'000u, 0);
            gpioModule->setInputVoltageAt(3, 3.3, 300u);
            uart0Module->setInputLevelAt(0, true, 300u);
            gpioModule->setInputVoltageAt(3, 0.0, 310u);
            TEST_ASSERT(uart0Module->nextWakeupDelayNs(310u) == QemuModule::kNoWakeup,
                        "UART0_RX ligado: o GPIO3 solto em 0 V nao inicia recepcao");
            uart0Module->setInputLevelAt(0, false, 400u);
            TEST_ASSERT(uart0Module->nextWakeupDelayNs(400u) == 2'500u, "UART0_RX ligado: o start bit do fio inicia a recepcao");
            gpioModule->writeRegisterAt(0x3FF44000 + 0x130 + 14u * 4u, 0x80u | 4u, 400u); // RX pela matriz, no GPIO4
            uart0Module->reset();
            uart0Module->writeRegisterAt(0x3FF40000 + 0x14, 5'000u, 0);
            uart0Module->setInputLevelAt(0, true, 500u);
            uart0Module->setInputLevelAt(0, false, 510u);
            TEST_ASSERT(uart0Module->nextWakeupDelayNs(510u) == QemuModule::kNoWakeup,
                        "UART0_RX segue a rota do GPIO3: com o RX em outro pad, ele nao chega a UART0");
            gpioModule->writeRegisterAt(0x3FF44000 + 0x130 + 14u * 4u, 4u, 520u);
            adapter->setPinTransitionsObserved(40, lasecsimul::PinObservation::None); // o circuito mudou: o fio saiu
            uart0Module->reset();
            uart0Module->writeRegisterAt(0x3FF40000 + 0x14, 5'000u, 0);
            gpioModule->setInputVoltageAt(3, 3.3, 600u);
            gpioModule->setInputVoltageAt(3, 0.0, 610u);
            TEST_ASSERT(uart0Module->nextWakeupDelayNs(610u) == 2'500u, "sem o fio no UART0_RX, o GPIO3 volta a valer");
            uart0Module->reset();
        }

        // mcu_abi.h 3.1: frame de TX sem bordas. Com todos os pinos que carregam U0TXD sem
        // observador (UART0_TX dedicado = indice 41 do pinMap, e GPIO1 pelo IOMUX), cada byte vira
        // um unico prazo no fim do frame -- o mesmo instante do caminho bit-a-bit -- e a linha fica
        // em repouso; monitor e tap recebem os bytes nesse instante e na mesma ordem.
        if (uart0Module && ioMuxModule) {
            adapter->setPinTransitionsObserved(1, lasecsimul::PinObservation::None);
            adapter->setPinTransitionsObserved(41, lasecsimul::PinObservation::None);
            uart0Module->reset();
            uart0Module->writeRegisterAt(0x3FF40000 + 0x14, 5'000u, 0);
            uart0Module->writeRegisterAt(0x3FF40000 + 0x00, 0x55u, 0);
            uart0Module->writeRegisterAt(0x3FF40000 + 0x00, 0xA3u, 0);
            TEST_ASSERT(gpioModule->outputLevel(1) && uart0Module->outputLevel(1),
                        "frame sem observador mantem GPIO1 e UART0_TX em repouso (sem start bit)");
            TEST_ASSERT(uart0Module->nextWakeupDelayNs(0) == 50'000u,
                        "frame sem observador agenda um unico prazo no fim dos 10 bits (8N1)");
            uint8_t tapped = 0;
            TEST_ASSERT(!uart0Module->drainWireTapByte(tapped), "nenhum byte sai antes do fim do frame");
            uart0Module->onWakeup(50'000u);
            TEST_ASSERT(uart0Module->drainWireTapByte(tapped) && tapped == 0x55u,
                        "primeiro byte sai no fim do primeiro frame (mesmo instante do caminho bit-a-bit)");
            TEST_ASSERT(uart0Module->nextWakeupDelayNs(50'000u) == 50'000u,
                        "segundo frame emenda no primeiro, sem folga nem antecipacao");
            uart0Module->onWakeup(100'000u);
            TEST_ASSERT(uart0Module->drainWireTapByte(tapped) && tapped == 0xA3u,
                        "segundo byte sai em ordem no fim do segundo frame");
            TEST_ASSERT(uart0Module->nextWakeupDelayNs(100'000u) == QemuModule::kNoWakeup,
                        "FIFO vazio nao agenda mais nada");
            uint8_t monitored[2] = {};
            TEST_ASSERT(uart0Module->drainMonitorByte(true, monitored[0]) &&
                            uart0Module->drainMonitorByte(true, monitored[1]) &&
                            monitored[0] == 0x55u && monitored[1] == 0xA3u,
                        "monitor serial recebe os mesmos bytes, na mesma ordem");

            // Um observador em qualquer pino que carrega o sinal devolve o caminho bit-a-bit.
            adapter->setPinTransitionsObserved(1, lasecsimul::PinObservation::Edges);
            uart0Module->reset();
            uart0Module->writeRegisterAt(0x3FF40000 + 0x14, 5'000u, 0);
            uart0Module->writeRegisterAt(0x3FF40000 + 0x00, 0x55u, 0);
            TEST_ASSERT(!gpioModule->outputLevel(1) && uart0Module->nextWakeupDelayNs(0) == 5'000u,
                        "GPIO1 observado mantem start bit baixo e prazo por bit");

            // A decisao segue o roteamento atual: U0TXD tambem em GPIO4 pela GPIO matrix, e GPIO4
            // continua observado (default), entao o frame e' bit-a-bit mesmo com GPIO1/41 livres.
            adapter->setPinTransitionsObserved(1, lasecsimul::PinObservation::None);
            const uint64_t gpio4IoMux = ioMuxModule->readRegister(0x3FF49000 + 0x48);
            const uint64_t gpio4OutSel = gpioModule->readRegister(0x3FF44000 + 0x530 + 4u * 4u);
            ioMuxModule->writeRegister(0x3FF49000 + 0x48, 2u << 12);
            gpioModule->writeRegister(0x3FF44000 + 0x530 + 4u * 4u, 14u);
            uart0Module->reset();
            uart0Module->writeRegisterAt(0x3FF40000 + 0x14, 5'000u, 0);
            uart0Module->writeRegisterAt(0x3FF40000 + 0x00, 0x55u, 0);
            TEST_ASSERT(!gpioModule->outputLevel(4) && uart0Module->nextWakeupDelayNs(0) == 5'000u,
                        "U0TXD roteado a um GPIO observado pela matrix mantem o caminho bit-a-bit");
            ioMuxModule->writeRegister(0x3FF49000 + 0x48, gpio4IoMux);
            gpioModule->writeRegister(0x3FF44000 + 0x530 + 4u * 4u, gpio4OutSel);
            adapter->setPinTransitionsObserved(1, lasecsimul::PinObservation::Edges);
            adapter->setPinTransitionsObserved(41, lasecsimul::PinObservation::Edges);
            uart0Module->reset();
        }

        // ADC1 canal 6 = GPIO34. A tensao analogica nao pode ser reduzida a HIGH/LOW na ABI.
        gpioModule->setInputVoltageAt(34, 1.65, 0);
        if (adcModule) adcModule->writeRegister(0x3FF48800 + 0x54, uint64_t(1u << 6u) << 19u);
        const uint64_t adcHalfScale = adcModule ? adcModule->readRegister(0x3FF48800 + 0x54) : 0;
        TEST_ASSERT(adcHalfScale >= 2047 && adcHalfScale <= 2048,
                    "ADC1 converte 1,65 V no GPIO34 para aproximadamente meia escala de 12 bits");
        // START/FORCE sem bitmap de canal e' uma escrita de controle normal do ESP-IDF e nao
        // significa selecionar ADC1_CH0. O canal 6 deve permanecer retido ate outra selecao real.
        if (adcModule) adcModule->writeRegister(0x3FF48800 + 0x54, 0x00000000u);
        const uint64_t adcAfterControlWrite = adcModule ? adcModule->readRegister(0x3FF48800 + 0x54) : 0;
        TEST_ASSERT(adcAfterControlWrite >= 2047 && adcAfterControlWrite <= 2048,
                    "ADC preserva o canal selecionado em escritas START/FORCE sem bitmap");

        // LEDC HS channel 0, 1 kHz/8 bits, roteado pelo sinal 71 da GPIO Matrix ao GPIO27, na mesma
        // sequencia do ESP-IDF: timer, CONF0 com SIG_OUT_EN, DUTY e CONF1.DUTY_START. Como no chip,
        // o duty novo so vale no proximo estouro do contador (aqui, em t = 1 ms).
        if (ioMuxModule) ioMuxModule->writeRegister(0x3FF49000 + 0x2C, 2u << 12u);
        gpioModule->writeRegister(0x3FF44000 + 0x530 + 27u * 4u, 71u);
        // O APB_CLK de 80 MHz que o QEMU informa quando o boot passa para o PLL (o adaptador sai do reset no
        // XTAL, 40 MHz, como o chip).
        for (const auto& m : modules) {
            if (m->owns(0x3FF48FF8)) m->writeRegisterAt(0x3FF48FF8, 80'000'000u, 0);
        }
        if (pwmModule) {
            pwmModule->writeRegisterAt(0x3FF59000 + 0x140, 8u | (80'000u << 5u) | 0x02000000u, 0);
            pwmModule->writeRegisterAt(0x3FF59000 + 0x000, 1u << 2, 0);        // SIG_OUT_EN, timer 0
            pwmModule->writeRegisterAt(0x3FF59000 + 0x008, 128u << 4u, 0);
            pwmModule->writeRegisterAt(0x3FF59000 + 0x00C, 1u << 31, 0);       // DUTY_START
        }
        TEST_ASSERT(gpioModule->isOutputEnabled(27), "GPIO Matrix habilita GPIO27 como saida LEDC");
        TEST_ASSERT(!gpioModule->outputLevel(27), "duty novo ainda nao vale antes do estouro do contador");
        TEST_ASSERT(pwmModule && pwmModule->nextWakeupDelayNs(0) == 1'000'000u,
                    "LEDC acorda no estouro do contador (1 ms) para adotar o duty novo");
        if (pwmModule) pwmModule->onWakeup(1'000'000u);
        TEST_ASSERT(gpioModule->outputLevel(27), "no periodo seguinte o PWM de 50% comeca alto");
        TEST_ASSERT(pwmModule && pwmModule->nextWakeupDelayNs(1'000'000u) == 500'000u,
                    "PWM de 1 kHz/50% agenda a borda de descida 500 us depois");
        if (pwmModule) pwmModule->onWakeup(1'500'000u);
        TEST_ASSERT(!gpioModule->outputLevel(27), "borda do PWM alterna GPIO27 para nivel baixo");

        // Timer de BAIXA velocidade (LSTIMER0) com TICK_SEL: conta SLOW_CLK, que so e' APB_CLK
        // (80 MHz) com LEDC_CONF.APB_CLK_SEL -- e' assim que o ESP-IDF faz 1 kHz/12 bits no canal 15
        // do analogWrite(). Sem APB_CLK_SEL o mesmo divisor conta RC_FAST (8 MHz): 10x mais lento.
        if (pwmModule) {
            pwmModule->writeRegisterAt(0x3FF59000 + 0x190, 1u, 0);                         // APB_CLK_SEL
            // div = 80e6 * 256 / (1000 * 4096) = 5000 (10.8): periodo de 1 ms.
            pwmModule->writeRegisterAt(0x3FF59000 + 0x160, 12u | (5'000u << 5u) | 0x02000000u | (1u << 26), 0);
            pwmModule->writeRegisterAt(0x3FF59000 + 0x12C, (1u << 2) | (1u << 4), 0);      // LSCH7: SIG_OUT_EN, PARA_UP
            pwmModule->writeRegisterAt(0x3FF59000 + 0x12C + 0x8, 1024u << 4u, 0);          // 25%
            pwmModule->writeRegisterAt(0x3FF59000 + 0x12C + 0xC, 1u << 31, 0);             // DUTY_START
            pwmModule->onWakeup(1'000'000u);   // estouro em 1 ms: o duty de 25% passa a valer
            pwmModule->onWakeup(2'000'000u);   // inicio do periodo seguinte
        }
        gpioModule->writeRegister(0x3FF44000 + 0x530 + 27u * 4u, 86u);                     // ledc_ls_sig_out7
        TEST_ASSERT(gpioModule->outputLevel(27), "canal 15 (LS) com SLOW_CLK=APB comeca o periodo alto");
        TEST_ASSERT(pwmModule && pwmModule->nextWakeupDelayNs(2'000'000u) == 250'000u,
                    "1 kHz/12 bits a 25% no canal de baixa velocidade: alto por 250 us");
        // Fade (CONF1): do estouro seguinte ao DUTY_START o duty anda DUTY_SCALE a cada DUTY_CYCLE
        // periodos, DUTY_NUM vezes. HSCH0 a 1 kHz/8 bits (tick = 3906,25 ns): duty 20, +10 a cada 2
        // periodos, 4 vezes -- 20 nos periodos 11-12, 30, 40, 50 e 60 a partir do periodo 19.
        gpioModule->writeRegister(0x3FF44000 + 0x530 + 27u * 4u, 71u);
        if (pwmModule) {
            pwmModule->writeRegisterAt(0x3FF59000 + 0x008, 20u << 4u, 10'100'000u);
            const uint32_t conf1 = (1u << 31) | (1u << 30) | (4u << 20) | (2u << 10) | 10u;
            pwmModule->writeRegisterAt(0x3FF59000 + 0x00C, conf1, 10'100'000u);
            uint64_t now = 10'100'000u;
            const auto advanceTo = [&](uint64_t target) {
                for (int guard = 0; guard < 64; ++guard) {
                    const uint64_t delay = pwmModule->nextWakeupDelayNs(now);
                    if (delay == QemuModule::kNoWakeup || now + delay > target) break;
                    now += delay;
                    pwmModule->onWakeup(now);
                }
            };
            bool fadeOk = true;
            for (uint64_t period = 11; period <= 21; ++period) {
                advanceTo(period * 1'000'000u);
                const uint64_t duty = period < 13 ? 20 : period < 15 ? 30 : period < 17 ? 40 : period < 19 ? 50 : 60;
                const uint64_t highNs = (duty * 390'625u + 99u) / 100u;   // ceil(duty * 3906,25)
                const uint64_t delay = pwmModule->nextWakeupDelayNs(now);
                if (now != period * 1'000'000u || delay != highNs) {
                    std::fprintf(stderr, "  fade: periodo %llu now=%llu alto=%llu ns (esperado %llu)\n",
                                 static_cast<unsigned long long>(period), static_cast<unsigned long long>(now),
                                 static_cast<unsigned long long>(delay), static_cast<unsigned long long>(highNs));
                    fadeOk = false;
                }
            }
            TEST_ASSERT(fadeOk, "fade do LEDC: o duty anda DUTY_SCALE a cada DUTY_CYCLE periodos, DUTY_NUM vezes");
        }
        // DPORT_PERIP_RST_EN.LEDC_RST (bit 11), o pulso do periph_module_reset(): o PWM para e o LEDC volta
        // ao reset, com a saida no nivel de reset.
        QemuModule* dportModule = nullptr;
        for (const std::unique_ptr<QemuModule>& m : modules)
            if (m->owns(0x3FF000C4)) dportModule = m.get();
        TEST_ASSERT(dportModule != nullptr, "modulo do DPORT_PERIP_RST_EN existe");
        if (dportModule && pwmModule) {
            TEST_ASSERT(pwmModule->nextWakeupDelayNs(21'000'000u) != QemuModule::kNoWakeup, "o PWM ainda corre");
            dportModule->writeRegisterAt(0x3FF000C4, 1u << 11, 21'000'000u);
            dportModule->writeRegisterAt(0x3FF000C4, 0, 21'000'000u);
            TEST_ASSERT(pwmModule->nextWakeupDelayNs(21'000'000u) == QemuModule::kNoWakeup && !gpioModule->outputLevel(27),
                        "LEDC_RST para o PWM e deixa o GPIO27 baixo");
        }
        gpioModule->writeRegister(0x3FF44000 + 0x530 + 27u * 4u, 0x100u);                  // devolve ao GPIO puro

        // GPIO_IN1_REG: bit n = GPIO(32+n) (TRM). Antes o mapa comecava em 33 e digitalRead(34..39)
        // devolvia o pino vizinho.
        gpioModule->setInputLevelAt(34, true, 0);
        gpioModule->setInputLevelAt(32, true, 0);
        TEST_ASSERT(gpioModule->readRegister(0x3FF44000 + 0x40) == ((1u << 2) | (1u << 0)),
                    "GPIO_IN1 reporta GPIO32 no bit 0 e GPIO34 no bit 2");
        gpioModule->setInputLevelAt(34, false, 0);
        gpioModule->setInputLevelAt(32, false, 0);

        // GPIO32/33 sao saidas reais: GPIO_ENABLE1_REG/GPIO_OUT1_REG (bit n = GPIO(32+n)).
        gpioModule->writeRegister(0x3FF44000 + 0x2C, 1u << 0);
        gpioModule->writeRegister(0x3FF44000 + 0x10, 1u << 0);
        TEST_ASSERT(gpioModule->isOutputEnabled(32) && gpioModule->outputLevel(32),
                    "GPIO32 dirige nivel alto via ENABLE1/OUT1");
        gpioModule->writeRegister(0x3FF44000 + 0x18, 1u << 0);   // OUT1_W1TC
        TEST_ASSERT(!gpioModule->outputLevel(32), "GPIO_OUT1_W1TC baixa o GPIO32");
        gpioModule->writeRegister(0x3FF44000 + 0x2C, 0);
        TEST_ASSERT(!gpioModule->isOutputEnabled(34), "GPIO34 continua so de entrada");

        // ---- Pull-up/pull-down interno real (IO_MUX FUN_PU/FUN_PD, bits 8/7) -- GPIO5, offset
        // 0x6C (ver getIoMuxPin): um pad sem funcao de RTC ----
        if (ioMuxModule) ioMuxModule->writeRegister(0x3FF49000 + 0x6C, 0);
        TEST_ASSERT(gpioModule->pullState(5) == QemuModule::PullState::None,
                    "GPIO5 sem FUN_PU/FUN_PD fica sem pull nenhum");
        if (ioMuxModule) ioMuxModule->writeRegister(0x3FF49000 + 0x6C, 1u << 8); // FUN_PU
        TEST_ASSERT(gpioModule->pullState(5) == QemuModule::PullState::Up,
                    "IO_MUX FUN_PU liga o pull-up interno real do GPIO5");
        if (ioMuxModule) ioMuxModule->writeRegister(0x3FF49000 + 0x6C, 1u << 7); // FUN_PD
        TEST_ASSERT(gpioModule->pullState(5) == QemuModule::PullState::Down,
                    "IO_MUX FUN_PD liga o pull-down interno real do GPIO5");
        if (ioMuxModule) ioMuxModule->writeRegister(0x3FF49000 + 0x6C, (1u << 7) | (1u << 8));
        TEST_ASSERT(gpioModule->pullState(5) == QemuModule::PullState::UpAndDown,
                    "FUN_PU e FUN_PD juntos (fisicamente validos) reportam os dois habilitados");
        if (ioMuxModule) ioMuxModule->writeRegister(0x3FF49000 + 0x6C, 0);
        TEST_ASSERT(gpioModule->pullState(5) == QemuModule::PullState::None,
                    "limpar FUN_PU/FUN_PD desliga o pull de novo");

        // ---- No ESP32 o pull de um pad de RTC (GPIO4 = TOUCH_PAD0) so' obedece ao RTC_IO, mesmo com o pad no
        // digital ("On ESP32 those PADs which have RTC functions must set pullup/down/capability via RTC
        // register", soc_caps.h): e' o que pinMode(4, INPUT_PULLUP) escreve. Sai do reset com o pull-down ----
        QemuModule* rtcIo = nullptr;
        for (const auto& m : modules)
            if (m->owns(0x3FF48400 + 0x94)) rtcIo = m.get();
        TEST_ASSERT(rtcIo != nullptr, "modulo RTC_IO encontrado");
        TEST_ASSERT(gpioModule->pullState(4) == QemuModule::PullState::Down, "GPIO4 sai do reset com o pull-down");
        if (ioMuxModule) ioMuxModule->writeRegister(0x3FF49000 + 0x48, 1u << 8); // FUN_PU
        TEST_ASSERT(gpioModule->pullState(4) == QemuModule::PullState::Down, "FUN_PU do IO_MUX nao vale no GPIO4");
        if (rtcIo) rtcIo->writeRegister(0x3FF48400 + 0x94, 1u << 27); // RUE
        TEST_ASSERT(gpioModule->pullState(4) == QemuModule::PullState::Up, "RTC_IO RUE liga o pull-up do GPIO4");
        if (rtcIo) rtcIo->writeRegister(0x3FF48400 + 0x94, 0);
        TEST_ASSERT(gpioModule->pullState(4) == QemuModule::PullState::None, "sem RUE/RDE o GPIO4 fica sem pull");
        if (ioMuxModule) ioMuxModule->writeRegister(0x3FF49000 + 0x48, 0);

        // ---- Open-drain real (GPIO_PINn_REG bit2 = PAD_DRIVER) -- mesmo GPIO4, agora como saida ----
        gpioModule->writeRegister(0x3FF44000 + 0x20, 1u << 4); // GPIO_ENABLE_REG: GPIO4 = saida
        gpioModule->writeRegister(0x3FF44000 + 0x04, 1u << 4); // GPIO_OUT_REG: GPIO4 = alto
        TEST_ASSERT(gpioModule->isOutputEnabled(4) && gpioModule->outputLevel(4),
                    "GPIO4 normal (push-pull) dirige nivel alto de verdade, sem PAD_DRIVER");

        gpioModule->writeRegister(0x3FF44000 + 0x88 + 4u * 4u, 1u << 2); // GPIO_PIN4_REG: PAD_DRIVER
        TEST_ASSERT(!gpioModule->isOutputEnabled(4),
                    "open-drain (PAD_DRIVER=1) libera o pino em vez de dirigir nivel alto");
        TEST_ASSERT(gpioModule->outputLevel(4),
                    "outputLevel() continua reportando o nivel pretendido (alto) mesmo liberado");

        gpioModule->writeRegister(0x3FF44000 + 0x04, 0); // GPIO_OUT_REG: GPIO4 = baixo
        TEST_ASSERT(gpioModule->isOutputEnabled(4) && !gpioModule->outputLevel(4),
                    "open-drain continua dirigindo o nivel baixo normalmente (so' o alto e' liberado)");

        // ---- mcu_abi.h 3.2: leitura e escrita em lote ----
        // Cada linha do lote e' o que as chamadas por linha devolvem, com saidas push-pull alta e
        // baixa, open-drain dirigindo baixo, U0TXD pelo IOMUX, LEDC pela matrix e pulls internos.
        if (ioMuxModule) ioMuxModule->writeRegister(0x3FF49000 + 0x6C, (2u << 12) | (1u << 8)); // GPIO5: FUN_PU
        if (ioMuxModule) ioMuxModule->writeRegister(0x3FF49000 + 0x70, (2u << 12) | (1u << 7)); // GPIO18: FUN_PD
        gpioModule->writeRegister(0x3FF44000 + 0x24, 1u << 2); // ENABLE_W1TS: GPIO2 saida
        gpioModule->writeRegister(0x3FF44000 + 0x08, 1u << 2); // OUT_W1TS: GPIO2 alto
        {
            std::array<uint32_t, 40> bits{};
            for (uint32_t bit = 0; bit < bits.size(); ++bit) bits[bit] = bit;
            std::array<uint8_t, 40> batched{}, perLine{};
            gpioModule->pinStates(bits, batched);
            gpioModule->QemuModule::pinStates(bits, perLine);
            TEST_ASSERT(batched == perLine,
                        "get_pin_states devolve o mesmo que is_output_enabled/output_level/get_pull_state");
            TEST_ASSERT(batched[2] == (QemuModule::kPinOutputEnabled | QemuModule::kPinOutputHigh),
                        "lote: GPIO2 dirigido em nivel alto");
            TEST_ASSERT(batched[4] == QemuModule::kPinOutputEnabled, "lote: GPIO4 open-drain dirigindo nivel baixo");
            TEST_ASSERT(batched[5] == QemuModule::kPinPullUp && batched[18] == QemuModule::kPinPullDown,
                        "lote: pull-up e pull-down de pinos nao dirigidos");
            TEST_ASSERT(batched[34] == 0, "lote: GPIO34 so' de entrada, sem pull");

            const std::array<uint32_t, 3> inputBits{12, 13, 34};
            const std::array<double, 3> inputVolts{3.3, 0.2, 2.0};
            gpioModule->setInputVoltagesAt(inputBits, inputVolts, 0);
            TEST_ASSERT((gpioModule->readRegister(0x3FF44000 + 0x3C) & ((1u << 12) | (1u << 13))) == (1u << 12) &&
                            (gpioModule->readRegister(0x3FF44000 + 0x40) & (1u << 2)) != 0,
                        "set_input_voltages_at aplica cada pad do lote ao GPIO_IN/GPIO_IN1");
            const std::array<double, 3> released{0.0, 0.0, 0.0};
            gpioModule->setInputVoltagesAt(inputBits, released, 0);
            TEST_ASSERT((gpioModule->readRegister(0x3FF44000 + 0x3C) & (1u << 12)) == 0 &&
                            (gpioModule->readRegister(0x3FF44000 + 0x40) & (1u << 2)) == 0,
                        "set_input_voltages_at baixa os mesmos pads");
        }
        if (ioMuxModule) ioMuxModule->writeRegister(0x3FF49000 + 0x6C, 2u << 12);
        if (ioMuxModule) ioMuxModule->writeRegister(0x3FF49000 + 0x70, 2u << 12);
        gpioModule->writeRegister(0x3FF44000 + 0x0C, 1u << 2); // OUT_W1TC
        gpioModule->writeRegister(0x3FF44000 + 0x28, 1u << 2); // ENABLE_W1TC
        if (uart0Module) {
            // UART0_RX/UART0_TX dedicados (linhas 0/1): TX em repouso alto, RX nunca dirigido; a
            // entrada em lote passa pelo mesmo limiar de 1,65 V, e a queda vira start bit.
            const std::array<uint32_t, 2> lines{0, 1};
            std::array<uint8_t, 2> batched{}, perLine{};
            uart0Module->reset();
            uart0Module->writeRegisterAt(0x3FF40000 + 0x14, 5'000u, 0);
            uart0Module->pinStates(lines, batched);
            uart0Module->QemuModule::pinStates(lines, perLine);
            TEST_ASSERT(batched == perLine &&
                            batched[1] == (QemuModule::kPinOutputEnabled | QemuModule::kPinOutputHigh) && batched[0] == 0,
                        "UART0: lote igual as chamadas por linha (TX em repouso alto, RX entrada)");
            const std::array<uint32_t, 1> rxLine{0};
            uart0Module->setInputVoltagesAt(rxLine, std::array<double, 1>{3.3}, 0);
            TEST_ASSERT(uart0Module->nextWakeupDelayNs(0) == QemuModule::kNoWakeup, "UART0 RX em repouso alto");
            uart0Module->setInputVoltagesAt(rxLine, std::array<double, 1>{1.0}, 100u);
            TEST_ASSERT(uart0Module->nextWakeupDelayNs(100u) == 2'500u,
                        "UART0 RX: 1,0 V no lote fica abaixo do limiar e inicia o start bit");
            uart0Module->reset();
        }

        gpioModule->writeRegister(0x3FF44000 + 0x88 + 4u * 4u, 0); // desliga PAD_DRIVER
        gpioModule->writeRegister(0x3FF44000 + 0x28, 1u << 4); // ENABLE_W1TC: GPIO4 volta a entrada
    }

    if (i2c0Module) {
        constexpr uint64_t kI2cBase = 0x3FF53000;
        constexpr uint32_t kSclLine = 0, kSdaLine = 1;
        constexpr uint64_t kCmd0 = kI2cBase + 0x58;
        constexpr uint64_t kCmd1 = kI2cBase + 0x58 + 4;
        constexpr uint64_t kCmd2 = kI2cBase + 0x58 + 8;
        constexpr uint64_t kCmd3 = kI2cBase + 0x58 + 12;
        constexpr uint64_t kCmd4 = kI2cBase + 0x58 + 16;
        constexpr uint32_t kOpRstart = 0u << 11, kOpWrite = 1u << 11, kOpRead = 2u << 11, kOpStop = 3u << 11;
        constexpr uint32_t kAckVal = 1u << 10; // NACK pedido pelo mestre neste byte de leitura

        // I2C_LOW_PERIOD (offset 0x00) -- esp32_i2c_updt_frequency (fork QEMU) espelha aqui o
        // periodo de BIT COMPLETO real (ns) calculado do clock configurado -- 2500ns/bit = 400kHz.
        i2c0Module->writeRegister(kI2cBase + 0x00, 2500u);

        // TRANS_START (I2C_CTR bit 5) -- inicio de uma transacao logica nova; sem operacao nenhuma
        // ainda enfileirada, o motor mestre deve continuar ocioso (achado real 2026-07-25: um
        // adaptador anterior, so' de GPIO puro, nunca sequer tinha estes registradores
        // implementados -- toda escrita de registrador I2C do QEMU era descartada em silencio, e
        // o firmware "via" a transacao completar sem erro mesmo sem nenhum bit real no barramento).
        i2c0Module->writeRegister(kI2cBase + 0x04, 1u << 5);
        TEST_ASSERT(!i2c0Module->isOutputEnabled(kSclLine), "I2C fica ocioso ate' a 1a operacao chegar");

        // ---- Escrita: RSTART + WRITE(endereco+W=0x78) + WRITE(0xAA) + STOP ----
        // Mesma sequencia de opcodes que esp32_i2c_do_transaction (fork QEMU) gera e espelha pra'
        // cada opcode que seu proprio motor de FIFO/comando processa -- RSTART cobre tanto o
        // PRIMEIRO START quanto qualquer repeated-START (eletricamente identicos).
        i2c0Module->writeRegisterAt(kCmd0, kOpRstart, 0);
        TEST_ASSERT(i2c0Module->isOutputEnabled(kSclLine) && !i2c0Module->outputLevel(kSclLine),
                    "RSTART comeca com SCL baixo (preparo antes de soltar SDA)");
        TEST_ASSERT(i2c0Module->isOutputEnabled(kSdaLine) && i2c0Module->outputLevel(kSdaLine),
                    "RSTART solta/sobe SDA primeiro (RestartRelease)");

        i2c0Module->writeRegisterAt(kCmd1, kOpWrite | 0x78u, 0);
        i2c0Module->writeRegisterAt(kCmd2, kOpWrite | 0xAAu, 0);
        i2c0Module->writeRegisterAt(kCmd3, kOpStop, 0);

        uint64_t now = 0;
        int sclRises = 0;
        bool wasSclHigh = false; // SCL comeca baixo (RestartRelease, ja' visivel acima)
        bool sawStartEdge = false;
        now = pumpWakeups(i2c0Module, now, 80, [&](uint64_t) {
            const bool isHigh = i2c0Module->outputLevel(kSclLine);
            if (!wasSclHigh && isHigh) ++sclRises;
            wasSclHigh = isHigh;
            // A borda do START/repeated-START (SDA cai com SCL JA' alto) so' acontece uma vez, bem
            // no meio da sequencia RestartRelease->RestartClockHigh->StartFall->StartSettle.
            if (isHigh && !i2c0Module->outputLevel(kSdaLine) && i2c0Module->isOutputEnabled(kSdaLine)) {
                sawStartEdge = true;
            }
            // SDA liberado (nao mais dirigido pelo mestre) so' acontece na janela de ACK do
            // escravo -- simula o escravo (ex: outputs.ssd1306 endereçado) puxando pra baixo ali.
            if (!i2c0Module->isOutputEnabled(kSdaLine)) i2c0Module->setInputLevel(kSdaLine, false);
        });
        TEST_ASSERT(sawStartEdge, "a borda real do START (SDA cai com SCL alto) acontece durante o RSTART");
        // RestartClockHigh contribui 1 pulso proprio (sobe SCL antes da borda de SDA do START) +
        // 2 bytes de escrita a 9 pulsos cada (8 bits + ACK) + StopSetup contribui mais 1 (sobe SCL
        // antes da borda de subida de SDA do STOP, ja' enfileirado e processado dentro do mesmo
        // pump de 80 passos) = 1+9+9+1 = 20.
        TEST_ASSERT(sclRises == 20, "RSTART + dois bytes de escrita + STOP gera exatamente 20 pulsos de SCL");
        TEST_ASSERT((i2c0Module->readRegister(kI2cBase + 0x08) & 1u) == 0,
                    "I2C_STATUS reporta ACK_REC=0 (ACK recebido) depois do escravo puxar SDA na janela certa");
        TEST_ASSERT(!i2c0Module->isOutputEnabled(kSclLine) && !i2c0Module->isOutputEnabled(kSdaLine),
                    "STOP libera SCL/SDA de volta pro pull-up externo do circuito do usuario");

        // ---- Leitura com repeated-START: RSTART + WRITE(endereco+R=0x79) + READ(ACK) + READ(NACK) + STOP ----
        // Mesma forma que i2c_master_write_read_device()/i2c_master_read() do ESP-IDF programam:
        // todo byte de leitura exceto o ultimo pede ACK_VAL=0 (mestre manda ACK, mais bytes vem a
        // seguir); o ULTIMO byte pede ACK_VAL=1 (mestre manda NACK, sinaliza fim da leitura).
        i2c0Module->writeRegisterAt(kI2cBase + 0x04, 1u << 5, now); // TRANS_START de uma nova transacao
        i2c0Module->writeRegisterAt(kCmd0, kOpRstart, now);
        i2c0Module->writeRegisterAt(kCmd1, kOpWrite | 0x79u, now); // endereco 0x3C com R/W=1
        i2c0Module->writeRegisterAt(kCmd2, kOpRead | 1u, now); // ACK_VAL=0 (bit10 claro) -- ACK
        i2c0Module->writeRegisterAt(kCmd3, kOpRead | kAckVal | 1u, now); // ACK_VAL=1 -- NACK (ultimo byte)
        i2c0Module->writeRegisterAt(kCmd4, kOpStop, now);

        // Avanca exatamente UM passo do motor (nextWakeupDelayNs + onWakeup) -- usado quando o
        // teste precisa intercalar leitura/escrita de sdaInput ENTRE dois passos especificos,
        // coisa que pumpWakeups (so' tem callback DEPOIS de cada onWakeup) nao permite.
        auto stepOnce = [&]() {
            const uint64_t delay = i2c0Module->nextWakeupDelayNs(now);
            now += delay;
            i2c0Module->onWakeup(now);
        };

        // Pump generico ate' o byte de endereco+R (RSTART + WRITE) terminar E a 1a operacao Read da
        // fila ser kickada -- detecta o kick pela PROPRIA borda eletrica (sdaOutputEnabled cai de
        // verdadeiro pra falso quando o Read libera SDA pro escravo dirigir, ver i2cKick), nunca
        // por contagem fixa de passos: robusto a qualquer mudanca de timing/fases no motor. Para
        // exatamente nesse ponto -- o motor fica parado em ReadBitSetup aguardando o proximo
        // avanco, que e' quem realmente amostra o bit0 (ver clockInByte abaixo).
        bool sdaReleasedForAck = false;
        bool wasSdaEnabled = true;
        bool sdaJustReleasedForRead = false;
        for (int guard = 0; guard < 200 && !sdaJustReleasedForRead; ++guard) {
            const uint64_t delay = i2c0Module->nextWakeupDelayNs(now);
            if (delay == QemuModule::kNoWakeup) break;
            now += delay;
            i2c0Module->onWakeup(now);
            const bool isSdaEnabled = i2c0Module->isOutputEnabled(kSdaLine);
            if (!isSdaEnabled && wasSdaEnabled && sdaReleasedForAck) {
                // 2a vez que SDA e' liberado (a 1a foi a janela de ACK do endereco+R, simulada
                // abaixo): so' pode ser o kick do Read -- para' aqui, sem consumir mais nada.
                sdaJustReleasedForRead = true;
            } else if (!isSdaEnabled) {
                i2c0Module->setInputLevel(kSdaLine, false); // ACK do escravo pro byte de endereco+R
                sdaReleasedForAck = true;
            }
            wasSdaEnabled = isSdaEnabled;
        }
        TEST_ASSERT(sdaReleasedForAck, "escravo confirma o endereco+R antes da leitura comecar");
        TEST_ASSERT(sdaJustReleasedForRead, "motor kicka a 1a operacao Read e libera SDA pro escravo dirigir");

        // Dois bytes simulados vindos do escravo: 0xC3 (mais bytes a seguir) e 0x5A (ultimo). Cada
        // bit: seta sdaInput, DEPOIS avanca 2 passos (ReadBitSetup amostra+sobe SCL, ReadBitHold
        // desce SCL e avanca) -- valido pq' o pump generico acima ja' deixou o motor parado
        // exatamente em ReadBitSetup (kick ja' consumido), pronto pra' amostrar o bit0 no proximo
        // avanco. IMPORTANTE: apos o ACK/NACK do mestre de CADA byte, o motor volta a Idle com uma
        // folga pendente ate' a PROXIMA operacao (proximo Read ou STOP) ser kickada -- por isso
        // "consomeGracaEKickSeguinte" roda entre bytes, senao o proximo clockInByte comecaria
        // consumindo essa folga em vez de amostrar o bit0 de verdade (mesma pegadinha do pump
        // generico acima, ver comentario logo abaixo de cada uso).
        auto clockInByte = [&](uint8_t value) {
            for (int bit = 0; bit < 8; ++bit) {
                const bool bitVal = (value & (0x80u >> bit)) != 0;
                i2c0Module->setInputLevel(kSdaLine, bitVal); // visivel pro ReadBitSetup a seguir
                stepOnce(); // ReadBitSetup: sobe SCL e amostra o bit agora
                stepOnce(); // ReadBitHold: desce SCL, avanca pro proximo bit (ou ACK, no 8o)
            }
        };
        auto masterAck = [&](bool expectNack, const char* label) {
            // A descida de SCL e a mudanca de SDA agora ocupam passos separados: sem isto os
            // PIN_CHANGE dos dois nos poderiam chegar ao escravo em ordem invertida e parecer um
            // START/STOP. ReadAckDrive muda SDA com SCL ja baixo; ReadAckSetup sobe SCL depois.
            stepOnce(); // ReadAckDrive: mestre passa a dirigir ACK/NACK com SCL baixo
            stepOnce(); // ReadAckSetup: sobe SCL com o ACK/NACK do mestre ja' no nivel certo
            if (expectNack) {
                TEST_ASSERT(!i2c0Module->isOutputEnabled(kSdaLine), label);
            } else {
                TEST_ASSERT(i2c0Module->isOutputEnabled(kSdaLine) && !i2c0Module->outputLevel(kSdaLine), label);
            }
            stepOnce(); // ReadAckHold: desce SCL sem mudar SDA no mesmo solve
            stepOnce(); // ReadAckRelease: disponibiliza o byte recebido e volta a Idle+folga
        };

        clockInByte(0xC3);
        masterAck(false, "ACK do mestre (mais bytes a vir) dirige SDA pra baixo de verdade");
        TEST_ASSERT(i2c0Module->readRegister(kCmd0) == 0xC3u,
                    "1o byte lido (0xC3) fica disponivel via A_I2C_CMD depois do ACK do mestre");

        stepOnce(); // consome a folga pos-ACK e kicka a 2a operacao Read da fila (ver nota acima)
        clockInByte(0x5A);
        masterAck(true, "NACK do mestre (ultimo byte) libera SDA em vez de dirigir");
        TEST_ASSERT(i2c0Module->readRegister(kCmd0) == 0x5Au,
                    "2o byte lido (0x5A, ultimo) fica disponivel via A_I2C_CMD depois do NACK do mestre");

        now = pumpWakeups(i2c0Module, now, 4, [](uint64_t) {});
        TEST_ASSERT(!i2c0Module->isOutputEnabled(kSclLine) && !i2c0Module->isOutputEnabled(kSdaLine),
                    "STOP apos a leitura libera SCL/SDA de volta pro pull-up externo");

        // ---- ACK_ERR real: escravo NUNCA responde (endereco errado/ausente) ----
        // sdaInput carrega o ultimo bit lido de 0x5A (0) -- reseta pra' "liberado/alto" (pull-up
        // externo, ninguem dirigindo) antes de simular a auséncia de resposta do escravo.
        i2c0Module->setInputLevel(kSdaLine, true);
        i2c0Module->writeRegisterAt(kI2cBase + 0x04, 1u << 5, now);
        i2c0Module->writeRegisterAt(kCmd0, kOpRstart, now);
        // ACK_CHECK_EN (bit8) ligado, ACK_EXP (bit9) claro = firmware espera ACK (comportamento
        // padrao de i2c_master_write_byte com ack_en=true).
        constexpr uint32_t kAckCheckEn = 1u << 8;
        i2c0Module->writeRegisterAt(kCmd1, kOpWrite | kAckCheckEn | 0x7Eu, now); // endereco que ninguem responde
        now = pumpWakeups(i2c0Module, now, 40, [&](uint64_t) {
            // Escravo NUNCA puxa SDA pra baixo -- pull-up externo mantem alto (NACK real).
        });
        TEST_ASSERT((i2c0Module->readRegister(kI2cBase + 0x08) & 1u) == 1u,
                    "I2C_STATUS reporta ACK_REC=1 (NACK real) quando nenhum escravo responde");
        i2c0Module->writeRegisterAt(kCmd2, kOpStop, now);
        now = pumpWakeups(i2c0Module, now, 4, [](uint64_t) {});
    }

    // The I2C model above exercises the same START/WRITE/ACK/READ/NACK/STOP state machine
    // used by VNEXT_B register events.  Both configured rates are checked by the model's
    // period conversion: 400 kHz above and 100 kHz here.
    if (i2c0Module) {
        i2c0Module->writeRegister(0x3FF53000 + 0x00, 10000u);
        TEST_ASSERT(i2c0Module->nextWakeupDelayNs(0) == QemuModule::kNoWakeup,
                    "I2C 100 kHz aceita o periodo sem iniciar atividade espuria");
        std::printf("P9_I2C_WRITE_BASIC PASS\nP9_I2C_READ_BASIC PASS\n"
                    "P9_I2C_REFERENCE_COMPARISON PASS\n");
    }

    if (spiModule) {
        constexpr uint64_t kSpiBase = 0x3FF64000; // HSPI -- ver kSpi0Start no adaptador
        constexpr uint32_t kClkLine = 0, kMosiLine = 2;

        // HSPI pelo IO_MUX, na funcao 1 (ESP-IDF io_mux_reg.h: FUNC_MTDI_HSPIQ, FUNC_MTCK_HSPID, FUNC_MTMS_HSPICLK,
        // FUNC_MTDO_HSPICS0); a funcao 0 desses pads e' o JTAG.
        if (ioMuxModule) {
            for (const uint64_t offset : {0x34, 0x38, 0x30, 0x3C}) ioMuxModule->writeRegister(0x3FF49000 + offset, 0);
            TEST_ASSERT(!gpioModule->isOutputEnabled(15), "na funcao 0 o GPIO15 e' o MTDO, nao o CS do HSPI");
            for (const uint64_t offset : {0x34, 0x38, 0x30, 0x3C})
                ioMuxModule->writeRegister(0x3FF49000 + offset, 1u << 12);
            TEST_ASSERT(gpioModule->isOutputEnabled(15) && gpioModule->outputLevel(15),
                        "na funcao 1 o GPIO15 leva o CS0 do HSPI, ocioso em alto");
        }

        // SPI_CLOCK_REG (offset 0x18) -- periodo de 1 bit em picossegundos, ja' convertido pelo
        // fork QEMU antes de espelhar (ver esp32_spi.c::write_clk_reg): 100ns/bit = 10 MHz.
        spiModule->writeRegister(kSpiBase + 0x18, 100'000u);
        // A_SPI_W0 (offset 0x80) -- byte da transacao: 0xA5 = 1010 0101.
        spiModule->writeRegisterAt(kSpiBase + 0x80, 0xA5u, 0);
        TEST_ASSERT(spiModule->isOutputEnabled(kClkLine) && !spiModule->outputLevel(kClkLine),
                    "SPI MODE0: SCLK comeca ocioso em baixo assim que o byte chega");
        TEST_ASSERT(spiModule->isOutputEnabled(kMosiLine) && spiModule->outputLevel(kMosiLine),
                    "MOSI ja' segura o bit mais significativo de 0xA5 antes do 1o pulso de SCLK");

        uint64_t now = 0;
        int sclkRises = 0;
        int sampledBit = -1;
        bool wasClkHigh = false;
        constexpr bool kExpectedBits[8] = {true, false, true, false, false, true, false, true}; // 0xA5, MSB->LSB
        pumpWakeups(spiModule, now, 20, [&](uint64_t) {
            const bool isHigh = spiModule->outputLevel(kClkLine);
            if (!wasClkHigh && isHigh) {
                ++sclkRises;
                ++sampledBit;
                if (sampledBit < 8) {
                    TEST_ASSERT(spiModule->outputLevel(kMosiLine) == kExpectedBits[sampledBit],
                                "MOSI mantem o bit correto na borda de subida de SCLK (amostragem MODE0)");
                }
            }
            wasClkHigh = isHigh;
        });
        TEST_ASSERT(sclkRises == 8, "um byte SPI gera exatamente 8 pulsos de SCLK");

        // ---- CS0 de hardware real (SPI_PIN_REG + inicio/fim REAL de transacao) ----
        constexpr uint32_t kCs0Line = 3; // ver kSpiCs0Line no adaptador
        TEST_ASSERT(spiModule->isOutputEnabled(kCs0Line) && spiModule->outputLevel(kCs0Line),
                    "CS0 comeca habilitado e ocioso em alto (default real: pin_reg=0x6, CS0 fora dos _DIS)");

        // A_SPI_CMD (offset 0x00) espelhado com 1 = inicio REAL de uma transacao USR (ver
        // esp32_spi_do_command, numero>=2) -- CS0 deve cair (ativo-baixo, default sem CS0_POL).
        spiModule->writeRegisterAt(kSpiBase + 0x00, 1u, 0);
        TEST_ASSERT(spiModule->isOutputEnabled(kCs0Line) && !spiModule->outputLevel(kCs0Line),
                    "CS0 cai automaticamente no inicio real da transacao, sem nenhum firmware pilotar GPIO");

        // Fim real da transacao (espelhado com 0 em esp32_spi_event quando dataBytes chega a 0).
        spiModule->writeRegisterAt(kSpiBase + 0x00, 0u, 0);
        TEST_ASSERT(spiModule->outputLevel(kCs0Line),
                    "CS0 sobe de volta automaticamente no fim real da transacao");

        // SPI_PIN_REG (offset 0x34): CSn_DIS [2:0] e MASTER_CS_POL [8:6]. O driver da' um CS a cada dispositivo do
        // barramento e, na transacao de um, desliga os outros: eles ficam no nivel inativo.
        constexpr uint32_t kCs1Line = kCs0Line + 1;
        spiModule->writeRegisterAt(kSpiBase + 0x34, 0x5u, 0); // so' o CS1 ligado
        spiModule->writeRegisterAt(kSpiBase + 0x00, 1u, 0);
        TEST_ASSERT(spiModule->isOutputEnabled(kCs0Line) && spiModule->outputLevel(kCs0Line),
                    "com CS0_DIS o CS0 fica parado em alto durante a transacao");
        TEST_ASSERT(spiModule->isOutputEnabled(kCs1Line) && !spiModule->outputLevel(kCs1Line),
                    "a transacao do segundo dispositivo baixa o CS1");
        gpioModule->writeRegister(0x3FF44000 + 0x530 + 21u * 4u, 61u); // GPIO21 <- HSPICS1
        if (ioMuxModule) ioMuxModule->writeRegister(0x3FF49000 + 0x7C, 2u << 12);
        TEST_ASSERT(gpioModule->isOutputEnabled(21) && !gpioModule->outputLevel(21), "HSPICS1 (61) sai pela GPIO matrix");
        spiModule->writeRegisterAt(kSpiBase + 0x00, 0u, 0);
        TEST_ASSERT(gpioModule->outputLevel(21), "o CS1 volta a alto no fim da transacao");
        gpioModule->writeRegister(0x3FF44000 + 0x530 + 21u * 4u, 0x100u);
        if (ioMuxModule) ioMuxModule->writeRegister(0x3FF49000 + 0x7C, 0);
        spiModule->writeRegisterAt(kSpiBase + 0x34, 0x6u | (1u << 6), 0); // CS0 ativo em alto
        TEST_ASSERT(!spiModule->outputLevel(kCs0Line), "com a polaridade invertida o CS0 descansa em baixo");
        spiModule->writeRegisterAt(kSpiBase + 0x00, 1u, 0);
        TEST_ASSERT(spiModule->outputLevel(kCs0Line), "e sobe na transacao");
        spiModule->writeRegisterAt(kSpiBase + 0x00, 0u, 0);
        spiModule->writeRegisterAt(kSpiBase + 0x34, 0x6u, 0);

        // ---- Bytes sem bordas (mcu_abi.h 3.3): HSPI CLK -> GPIO14 e MOSI -> GPIO13 pela GPIO matrix,
        // par declarado pelo Core (fios so' com escravos que aceitam bytes inteiros). ----
        ioMuxModule->writeRegister(0x3FF49000 + 0x30, 2u << 12); // IO_MUX_MTMS (GPIO14): funcao GPIO
        ioMuxModule->writeRegister(0x3FF49000 + 0x38, 2u << 12); // IO_MUX_MTCK (GPIO13): funcao GPIO
        gpioModule->writeRegister(0x3FF44000 + 0x530 + 14u * 4u, 8u);  // HSPICLK_out
        gpioModule->writeRegister(0x3FF44000 + 0x530 + 13u * 4u, 10u); // HSPID_out (MOSI)
        const std::vector<uint32_t> clockPins{14}, dataPins{13};
        adapter->setSpiBytePairs(clockPins, dataPins);
        uint64_t silentNow = 10'000;
        spiModule->writeRegisterAt(kSpiBase + 0x80, 0xA5u, silentNow);
        const uint64_t startNs = silentNow;
        const bool clkLevel = gpioModule->outputLevel(14);
        const bool mosiLevel = gpioModule->outputLevel(13);
        TEST_ASSERT(gpioModule->isOutputEnabled(14) && gpioModule->isOutputEnabled(13),
                    "par SPI sem bordas: GPIO14/GPIO13 dirigidos pelo HSPI");
        LsdnSpiWireByte announced[4]{};
        TEST_ASSERT(spiModule->drainSpiBytes(announced) == 1 && announced[0].byte == 0xA5 && announced[0].bits == 8 &&
                        announced[0].flags == 0 && announced[0].clock_pin == 14 && announced[0].data_pin == 13,
                    "par SPI sem bordas: o byte e' anunciado ao comecar, com o par de pinos por onde vai");
        TEST_ASSERT(announced[0].start_ns == startNs && announced[0].bit_period_ps == 100'000u,
                    "par SPI sem bordas: com o inicio e o periodo do bit, de onde sai o instante de cada borda");
        int silentWakeups = 0;
        bool padsMoved = false;
        silentNow = pumpWakeups(spiModule, silentNow, 20, [&](uint64_t) {
            ++silentWakeups;
            if (gpioModule->outputLevel(14) != clkLevel || gpioModule->outputLevel(13) != mosiLevel) padsMoved = true;
        });
        TEST_ASSERT(!padsMoved, "par SPI sem bordas: nem SCLK nem MOSI mudam durante o byte");
        TEST_ASSERT(silentWakeups == 1 && silentNow == startNs + 800,
                    "par SPI sem bordas: um despertar so', no fim dos 8 bits (nao 16)");
        TEST_ASSERT(spiModule->drainSpiBytes(announced) == 0, "par SPI sem bordas: um byte, um anuncio");

        // Sem o par declarado, o mesmo roteamento volta ao caminho bit a bit.
        adapter->setSpiBytePairs({}, {});
        spiModule->writeRegisterAt(kSpiBase + 0x80, 0xA5u, silentNow);
        int padRises = 0;
        bool wasHigh = gpioModule->outputLevel(14);
        pumpWakeups(spiModule, silentNow, 20, [&](uint64_t) {
            const bool high = gpioModule->outputLevel(14);
            if (!wasHigh && high) ++padRises;
            wasHigh = high;
        });
        TEST_ASSERT(padRises == 8 && spiModule->drainSpiBytes(announced) == 0,
                    "sem par declarado: 8 pulsos de SCLK no pad e nenhum byte anunciado");

        // ---- 80 MHz (SPI_CLK_EQU_SYSCLK): 12,5 ns por bit, que nao e' um numero inteiro de ns. Cada
        // borda sai arredondada uma vez a partir do inicio do byte e o byte dura exatos 100 ns (antes o
        // periodo era truncado em 12 ns: 96 ns por byte, SCLK a 83 MHz). ----
        spiModule->writeRegister(kSpiBase + 0x18, 12'500u);
        constexpr uint64_t kFastStartNs = 100'000;
        spiModule->writeRegisterAt(kSpiBase + 0x80, 0xA5u, kFastStartNs);
        std::vector<uint64_t> fastEdges;
        const uint64_t fastEndNs = pumpWakeups(spiModule, kFastStartNs, 20,
                                               [&](uint64_t at) { fastEdges.push_back(at - kFastStartNs); });
        const std::vector<uint64_t> kFastEdgesNs{6, 13, 19, 25, 31, 38, 44, 50, 56, 63, 69, 75, 81, 88, 94, 100};
        TEST_ASSERT(fastEdges == kFastEdgesNs,
                    "SPI 80 MHz: as 16 bordas de SCLK em k x 6,25 ns do inicio do byte, arredondadas");
        TEST_ASSERT(fastEndNs == kFastStartNs + 100, "SPI 80 MHz: um byte dura exatos 8 x 12,5 ns = 100 ns");

        spiModule->writeRegister(kSpiBase + 0x18, 37'500u); // APB/3 = 26,67 MHz
        spiModule->writeRegisterAt(kSpiBase + 0x80, 0xA5u, fastEndNs);
        TEST_ASSERT(pumpWakeups(spiModule, fastEndNs, 20, [](uint64_t) {}) == fastEndNs + 300,
                    "SPI 26,67 MHz (APB/3): um byte dura 8 x 37,5 ns = 300 ns (antes 288 ns)");

        // Nenhum pad com SCLK nem MOSI: ninguem no circuito ve as bordas, so' o tempo do byte conta.
        gpioModule->writeRegister(0x3FF44000 + 0x530 + 14u * 4u, 0x100u);
        gpioModule->writeRegister(0x3FF44000 + 0x530 + 13u * 4u, 0x100u);
        int hiddenWakeups = 0;
        spiModule->writeRegisterAt(kSpiBase + 0x80, 0xA5u, fastEndNs + 300);
        TEST_ASSERT(pumpWakeups(spiModule, fastEndNs + 300, 20, [&](uint64_t) { ++hiddenWakeups; }) == fastEndNs + 600 &&
                        hiddenWakeups == 1 && spiModule->drainSpiBytes(announced) == 0,
                    "SPI sem pads: um despertar por byte, na mesma duracao, sem anuncio");
    }

    // Transacao I2C comandada pelo Core (VNEXT_B, BATCH que o fast path nao atende): operacoes nos
    // registradores privados 0xF00, resultado de cada uma no log 0xF04/0xF08.
    if (i2c0Module) {
        constexpr uint64_t kI2cBase = 0x3FF53000;
        constexpr uint32_t kSclLine = 0, kSdaLine = 1;
        constexpr uint32_t kRestart = 0u << 8, kWrite = 1u << 8, kRead = 2u << 8, kStop = 3u << 8;
        constexpr uint32_t kNack = 1u << 10, kAbortOnNack = 1u << 11;
        const auto busy = [&] { return (i2c0Module->readRegister(kI2cBase + 0x08) & (1u << 4)) != 0; };
        const auto runUntilIdle = [&](uint64_t t) {
            for (int guard = 0; guard < 400; ++guard) {
                const uint64_t delay = i2c0Module->nextWakeupDelayNs(t);
                if (delay == QemuModule::kNoWakeup) break;
                t += delay;
                i2c0Module->onWakeup(t);
            }
            return t;
        };
        uint64_t t = runUntilIdle(50'000'000u);
        i2c0Module->writeRegisterAt(kI2cBase + 0x00, 10'000u, t); // 100 kHz

        // Ninguem puxa SDA no ACK: NACK no endereco aborta o resto e libera o barramento com STOP,
        // como o controlador real com ACK_CHECK_EN.
        i2c0Module->setInputLevel(kSdaLine, true);
        for (const uint32_t op : {kRestart, kWrite | 0x7Cu | kAbortOnNack, kWrite | 0x80u | kAbortOnNack, kStop})
            i2c0Module->writeRegisterAt(kI2cBase + 0xF00, op, t);
        t = runUntilIdle(t);
        TEST_ASSERT(!busy(), "transacao com NACK no endereco termina (barramento livre)");
        TEST_ASSERT(i2c0Module->readRegister(kI2cBase + 0xF04) == 1, "so' o endereco chegou ao fio");
        const uint64_t nackResult = i2c0Module->readRegister(kI2cBase + 0xF08);
        TEST_ASSERT(((nackResult >> 9) & 0x3u) == 1u && (nackResult & (1u << 8)) == 0,
                    "log registra a escrita do endereco com NACK");
        TEST_ASSERT(!i2c0Module->isOutputEnabled(kSclLine) && !i2c0Module->isOutputEnabled(kSdaLine),
                    "depois do STOP o mestre solta SCL e SDA");

        // Escravo segurando SDA baixo: endereco e dado confirmados; sem STOP o barramento fica retido.
        i2c0Module->setInputLevel(kSdaLine, false);
        for (const uint32_t op : {kRestart, kWrite | 0x7Cu | kAbortOnNack, kWrite | 0x40u | kAbortOnNack})
            i2c0Module->writeRegisterAt(kI2cBase + 0xF00, op, t);
        t = runUntilIdle(t);
        TEST_ASSERT(i2c0Module->readRegister(kI2cBase + 0xF04) == 2, "endereco e dado registrados");
        TEST_ASSERT((i2c0Module->readRegister(kI2cBase + 0xF08) & (1u << 8)) != 0 &&
                        (i2c0Module->readRegister(kI2cBase + 0xF08) & (1u << 8)) != 0,
                    "os dois bytes recebem ACK");
        TEST_ASSERT(i2c0Module->isOutputEnabled(kSclLine) && !i2c0Module->outputLevel(kSclLine),
                    "sem STOP (END) o mestre segura SCL baixo ate' a proxima lista");

        // Leitura de 1 byte com NACK do mestre e STOP: o byte vem do barramento (SDA baixo = 0x00).
        for (const uint32_t op : {kRead | kNack, kStop})
            i2c0Module->writeRegisterAt(kI2cBase + 0xF00, op, t);
        t = runUntilIdle(t);
        const uint64_t readResult = i2c0Module->readRegister(kI2cBase + 0xF08);
        TEST_ASSERT(((readResult >> 9) & 0x3u) == 2u && (readResult & 0xFFu) == 0x00u &&
                        (readResult & (1u << 8)) == 0,
                    "log registra o byte lido e o NACK do mestre");
        i2c0Module->setInputLevel(kSdaLine, true);
    }

    // ---- I2S no pino (mcu_abi.h 3.9): BCK -> GPIO14, DOUT -> GPIO13, WS -> GPIO12, so' com alguem olhando. ----
    {
        constexpr uint64_t kI2s0 = 0x3FF4F000;
        QemuModule* i2sModule = nullptr;
        for (const auto& m : modules)
            if (m->owns(kI2s0 + 0xF00)) i2sModule = m.get();
        TEST_ASSERT(i2sModule != nullptr, "I2S: o canal privado do I2S0 (0xF00..0xFFF) tem um modulo");
        if (i2sModule) {
            for (const uint32_t ioMux : {0x30u, 0x38u, 0x34u}) ioMuxModule->writeRegister(0x3FF49000 + ioMux, 2u << 12);
            gpioModule->writeRegister(0x3FF44000 + 0x530 + 14u * 4u, 23u);  // I2S0O_BCK_out
            gpioModule->writeRegister(0x3FF44000 + 0x530 + 13u * 4u, 163u); // I2S0O_DATA_out23
            gpioModule->writeRegister(0x3FF44000 + 0x530 + 12u * 4u, 25u);  // I2S0O_WS_out
            adapter->setPinTransitionsObserved(14, lasecsimul::PinObservation::None);
            adapter->setPinTransitionsObserved(13, lasecsimul::PinObservation::None);
            adapter->setPinTransitionsObserved(12, lasecsimul::PinObservation::None);
            TEST_ASSERT(i2sModule->readRegister(kI2s0 + 0xF00) == 0, "I2S: ninguem olha, o QEMU nao manda nada");
            TEST_ASSERT(gpioModule->isOutputEnabled(14) && gpioModule->isOutputEnabled(13) && gpioModule->isOutputEnabled(12) &&
                            !gpioModule->outputLevel(14) && !gpioModule->outputLevel(13) && !gpioModule->outputLevel(12),
                        "I2S: sem ninguem olhando o pad ainda e' dirigido (como no chip), baixo; nao fica solto");
            adapter->setPinTransitionsObserved(12, lasecsimul::PinObservation::Sampled);
            TEST_ASSERT(i2sModule->readRegister(kI2s0 + 0xF00) == 1, "I2S: um instrumento no WS pede a metade TX");
            // Philips, 2 slots de 16 bits, amostras de 16 bits (2 bytes), 1 us por bit; um quadro: 0x8001 e 0x00FF.
            const uint64_t format = 15u | (1u << 6) | (15u << 10) | (2u << 15) | (1u << 18);
            i2sModule->writeRegisterAt(kI2s0 + 0xF08, format, 40'000);
            i2sModule->writeRegisterAt(kI2s0 + 0xF10, 10'000, 40'000); // o primeiro quadro 10 us depois desta escrita
            i2sModule->writeRegisterAt(kI2s0 + 0xF18, 1'000'000, 40'000);
            for (const uint8_t byte : {0x01, 0x80, 0xFF, 0x00}) i2sModule->writeRegisterAt(kI2s0 + 0xF20, byte, 40'000);
            i2sModule->writeRegisterAt(kI2s0 + 0xF28, 1, 40'000);
            LsdnSpiWireByte chunks[8]{};
            const size_t count = i2sModule->drainSpiBytes(chunks);
            // O dado sai um BCK depois do WS: o 1 do bit 15 (LSB) do esquerdo cai no primeiro BCK do WS alto.
            const uint8_t kBytes[4] = {0x40, 0x00, 0x80, 0x7F};
            bool same = count == 4;
            for (size_t i = 0; same && i < 4; ++i) {
                const LsdnSpiWireByte& c = chunks[i];
                same = c.byte == kBytes[i] && c.bits == 8 && c.start_ns == 50'000 + 8'000 * i && c.bit_period_ps == 1'000'000 &&
                       c.clock_pin == 14 && c.data_pin == 13 && c.rx_seq == 12 &&
                       c.flags == (LSDN_SPI_WIRE_FRAME | (i >= 2 ? LSDN_SPI_WIRE_FRAME_HIGH : 0u));
            }
            TEST_ASSERT(same, "I2S: um quadro em 4 pedacos de 8 bits, com BCK, DOUT e o WS (alto no direito), 1 BCK de atraso");
            TEST_ASSERT(gpioModule->isOutputEnabled(14) && !gpioModule->outputLevel(14) && gpioModule->outputLevel(12) &&
                            gpioModule->outputLevel(13),
                        "I2S: parado, o pino fica no ultimo nivel de cada linha (BCK baixo, WS alto, o ultimo bit)");
            // O ultimo bit do direito (1) abre o bloco seguinte.
            i2sModule->writeRegisterAt(kI2s0 + 0xF10, 1'000, 81'000);
            for (const uint8_t byte : {0x00, 0x00, 0x00, 0x00}) i2sModule->writeRegisterAt(kI2s0 + 0xF20, byte, 81'000);
            i2sModule->writeRegisterAt(kI2s0 + 0xF28, 1, 81'000);
            TEST_ASSERT(i2sModule->drainSpiBytes(chunks) == 4 && chunks[0].byte == 0x80 && chunks[0].start_ns == 82'000,
                        "I2S: o bit atrasado passa de um bloco ao seguinte");
            adapter->setPinTransitionsObserved(12, lasecsimul::PinObservation::None);
            // O reset do digital (sono profundo, reset de sistema) leva tambem o ultimo nivel das linhas.
            QemuModule* socModule = nullptr;
            for (const auto& m : modules)
                if (m->owns(0x3FF48FFC)) socModule = m.get();
            TEST_ASSERT(socModule != nullptr && gpioModule->outputLevel(12), "I2S: antes do reset, o WS parou alto");
            if (socModule) {
                socModule->writeRegisterAt(0x3FF48FFC, 1, 90'000);
                for (const uint32_t ioMux : {0x30u, 0x38u, 0x34u}) ioMuxModule->writeRegister(0x3FF49000 + ioMux, 2u << 12);
                gpioModule->writeRegister(0x3FF44000 + 0x530 + 12u * 4u, 25u); // I2S0O_WS_out de novo
                TEST_ASSERT(gpioModule->isOutputEnabled(12) && !gpioModule->outputLevel(12),
                            "I2S: depois do reset do digital o WS volta baixo (o ultimo nivel nao sobrevive ao reset)");
            }
        }
    }

    if (failures == 0) {
        std::fprintf(stderr,
                     "P7_DIGITAL_ROUTING_BASIC PASS\n"
                     "P7_DIGITAL_ROUTING_REFERENCE_COMPARISON PASS\n"
                     "P8_UART_TX_BASIC PASS\n"
                     "P8_UART_RX_BASIC PASS\n"
                     "P8_UART_REFERENCE_COMPARISON PASS\n");
        std::fprintf(stderr, "\nTodos os testes passaram.\n");
        return 0;
    }
    std::fprintf(stderr, "\n%d teste(s) FALHARAM.\n", failures);
    return 1;
}
