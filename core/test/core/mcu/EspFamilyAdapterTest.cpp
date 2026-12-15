// O contrato comum dos adaptadores da familia ESP (mcu-adapters/espressif-common) com a DLL de verdade de cada chip:
// o mesmo teste para todos, e de cada um so' o que o seu chip.hpp tem de diferente. Um chip novo e' uma linha em
// kChips. O que o ESP32 tem de so' dele continua em Esp32AdapterTest.cpp; o caminho inteiro, com o QEMU e firmware,
// em scripts/test-mcu-board.mjs.
#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>
#include "plugins/GlobalPluginCache.hpp"
#include "plugins/PluginRuntime.hpp"

using namespace lasecsimul;
using namespace lasecsimul::plugins;

namespace {

struct Chip {
    const char* id;
    const char* machine;
    const char* dll;
    uint64_t gpio, ioMux, rtcIo, uart1;
    uint64_t outSel, inSel;        // GPIO_FUNC0_OUT_SEL_CFG e GPIO_FUNC0_IN_SEL_CFG
    uint32_t u1TxSignal, u1RxSignal;
    uint32_t plainPin, highPin;    // sem funcao de RTC; e um acima de 31
    uint64_t plainMux, highMux;    // os registradores deles no IO_MUX
    uint32_t gpioFunction;         // a funcao do IO_MUX que entrega o pad a' GPIO matrix
    uint32_t rtcPin;               // um pad de RTC, no digital
    uint64_t rtcPinMux, rtcPinReg; // os registradores dele no IO_MUX e no RTC_IO
    bool pullFromRtc;              // no digital, o pull dele vem do RTC_IO (ESP32) ou do IO_MUX (os outros)
};

constexpr Chip kChips[] = {
#ifdef ESP32_ADAPTER_DLL_PATH
    {"espressif.esp32", "esp32-simul", ESP32_ADAPTER_DLL_PATH, 0x3FF44000, 0x3FF49000, 0x3FF48400, 0x3FF50000,
     0x530, 0x130, 17, 17, 18, 33, 0x70, 0x20, 2, 4, 0x48, 0x94, true},
#endif
#ifdef ESP32S3_ADAPTER_DLL_PATH
    {"espressif.esp32s3", "esp32s3-simul", ESP32S3_ADAPTER_DLL_PATH, 0x60004000, 0x60009000, 0x60008400, 0x60010000,
     0x554, 0x154, 15, 15, 38, 47, 0x04 + 4 * 38, 0x04 + 4 * 47, 1, 4, 0x04 + 4 * 4, 0x84 + 4 * 4, false},
#endif
};

int failures = 0;

void check(const Chip& chip, bool ok, const std::string& what) {
    std::fprintf(stderr, "  %s: %s %s\n", ok ? "OK" : "FALHOU", chip.id, what.c_str());
    if (!ok) ++failures;
}

struct Board {
    std::unique_ptr<IMcuAdapter> adapter;
    std::vector<std::unique_ptr<QemuModule>> modules;

    QemuModule* owner(uint64_t address) const {
        for (const auto& module : modules)
            if (module->owns(address)) return module.get();
        return nullptr;
    }
    void write(uint64_t address, uint64_t value, uint64_t nowNs = 0) const {
        if (QemuModule* module = owner(address)) module->writeRegisterAt(address, value, nowNs);
    }
    // Os despertares de todos ate' `untilNs`, como o Core os agenda; devolve as paradas do guest nesse caminho.
    std::vector<uint64_t> run(uint64_t& nowNs, uint64_t untilNs) const {
        std::vector<uint64_t> stops, delays(modules.size()), hard(modules.size());
        for (;;) {
            if (!adapter->moduleWakeups(nowNs, delays, hard)) return stops;
            uint64_t next = QemuModule::kNoWakeup, stop = QemuModule::kNoWakeup;
            for (size_t i = 0; i < modules.size(); ++i) {
                if (delays[i] != QemuModule::kNoWakeup) next = std::min(next, nowNs + delays[i]);
                stop = std::min(stop, hard[i]);
            }
            const uint64_t due = std::min(next, std::max(stop, nowNs));
            if (due > untilNs || (next == QemuModule::kNoWakeup && stop == QemuModule::kNoWakeup)) break;
            if (stop != QemuModule::kNoWakeup && std::max(stop, nowNs) <= due) stops.push_back(due);
            nowNs = due;
            for (const auto& module : modules) module->onWakeup(nowNs);
        }
        nowNs = untilNs;
        return stops;
    }
};

void testChip(const Chip& chip) {
    if (!std::filesystem::exists(chip.dll)) {
        std::fprintf(stderr, "  PULADO: %s nao existe -- rode 'npm run build:mcu-adapters'\n", chip.dll);
        return;
    }
    GlobalPluginCache cache;
    cache.setActiveMcuModule(chip.id, cache.loader().loadMcuPlugin(chip.dll));
    PluginRuntime runtime(cache);
    Board board;
    board.adapter = runtime.createMcuAdapter(chip.id);
    check(chip, board.adapter != nullptr && std::string(board.adapter->chipId()) == chip.id, "carrega e diz o chip");
    if (!board.adapter) return;

    const QemuLaunchSpec launch = board.adapter->buildLaunchArgs("firmware.bin");
    check(chip, std::find(launch.args.begin(), launch.args.end(), chip.machine) != launch.args.end(), "pede a maquina certa");
    board.modules = board.adapter->createModules();
    check(chip, board.modules.size() == board.adapter->memoryRegions().size(), "um modulo por regiao");

    QemuModule* gpio = board.owner(chip.gpio);
    check(chip, gpio && board.owner(chip.ioMux) && board.owner(chip.rtcIo) && board.owner(chip.uart1), "os modulos dos pads");
    if (!gpio) return;

    // GPIO_OUT/ENABLE e os seus _W1TS, e os do segundo registrador (GPIO32 em diante), com o pad na GPIO matrix.
    const uint32_t high = chip.highPin - 32;
    board.write(chip.ioMux + chip.plainMux, uint64_t(chip.gpioFunction) << 12);
    board.write(chip.ioMux + chip.highMux, uint64_t(chip.gpioFunction) << 12);
    board.write(chip.gpio + chip.outSel + 4 * 18, 0x100);
    board.write(chip.gpio + chip.outSel + 4 * chip.highPin, 0x100);
    board.write(chip.ioMux + (chip.plainPin == 18 ? chip.plainMux : 0x04 + 4 * 18), uint64_t(chip.gpioFunction) << 12);
    check(chip, !gpio->isOutputEnabled(18) && !gpio->isOutputEnabled(chip.highPin), "os pads comecam soltos");
    board.write(chip.gpio + 0x20, 1u << 18);
    board.write(chip.gpio + 0x04, 1u << 18);
    check(chip, gpio->isOutputEnabled(18) && gpio->outputLevel(18), "GPIO_OUT e GPIO_ENABLE dirigem o GPIO18");
    board.write(chip.gpio + 0x2C, 1u << high);
    board.write(chip.gpio + 0x10, 1u << high);
    check(chip, gpio->isOutputEnabled(chip.highPin) && gpio->outputLevel(chip.highPin), "GPIO_OUT1 e GPIO_ENABLE1 dirigem um pad acima do 31");
    board.write(chip.gpio + 0x10, 0);
    board.write(chip.gpio + 0x2C, 0);
    board.write(chip.gpio + 0x20, 0);

    // Os pulls: o do IO_MUX num pad comum; num de RTC depende do chip.
    board.write(chip.ioMux + chip.plainMux, (uint64_t(chip.gpioFunction) << 12) | (1u << 8));
    check(chip, gpio->pullState(chip.plainPin) == QemuModule::PullState::Up, "FUN_WPU liga o pull-up de um pad comum");
    board.write(chip.ioMux + chip.plainMux, uint64_t(chip.gpioFunction) << 12);
    board.write(chip.rtcIo + chip.rtcPinReg, 0);
    board.write(chip.ioMux + chip.rtcPinMux, (uint64_t(chip.gpioFunction) << 12) | (1u << 8));
    check(chip, gpio->pullState(chip.rtcPin) == (chip.pullFromRtc ? QemuModule::PullState::None : QemuModule::PullState::Up),
          "um pad de RTC no digital: o pull do IO_MUX");
    board.write(chip.ioMux + chip.rtcPinMux, uint64_t(chip.gpioFunction) << 12);
    board.write(chip.rtcIo + chip.rtcPinReg, 1u << 27);
    check(chip, gpio->pullState(chip.rtcPin) == (chip.pullFromRtc ? QemuModule::PullState::Up : QemuModule::PullState::None),
          "um pad de RTC no digital: o pull do RTC_IO");

    // A UART1 pela GPIO matrix: o TX em repouso dirige alto; quatro bytes seguidos no RX chegam ao guest, com uma
    // parada dele no fim do primeiro e nenhuma a cada bit.
    constexpr uint64_t bit = 8680;
    board.write(chip.uart1 + 0x14, bit);                          // CLKDIV: o QEMU manda o tempo de um bit, em ns
    board.write(chip.uart1 + 0x20, 0x1Cu | (1u << 27));           // 8N1, APB (no ESP32)
    board.write(chip.gpio + chip.outSel + 4 * 18, chip.u1TxSignal);
    check(chip, gpio->isOutputEnabled(18) && gpio->outputLevel(18), "U1TXD em repouso dirige alto o pad escolhido");
    board.write(chip.gpio + chip.inSel + 4 * chip.u1RxSignal, (1u << 7) | 19u);
    gpio->setInputLevelAt(19, true, 0);
    uint64_t now = 0;
    board.run(now, 1'000'000); // o pad estava em baixo ate' aqui: a UART descarta esse falso start
    const uint64_t start = now;
    std::vector<uint64_t> stops;
    const std::string text = "ESP!";
    for (const char c : text) {
        const uint32_t frame = 0x200u | (static_cast<uint8_t>(c) << 1);
        for (int i = 0; i < 10; ++i) {
            gpio->setInputLevelAt(19, ((frame >> i) & 1u) != 0, now);
            const std::vector<uint64_t> more = board.run(now, now + bit);
            stops.insert(stops.end(), more.begin(), more.end());
        }
    }
    std::vector<uint64_t> rest = board.run(now, now + 20 * bit);
    stops.insert(stops.end(), rest.begin(), rest.end());
    std::array<LsdnGuestEvent, 16> events{};
    const size_t count = board.adapter->drainGuestEvents(events);
    std::string seen;
    for (size_t i = 0; i < count; ++i)
        if (events[i].kind == LSDN_GUEST_EVENT_UART_RX && events[i].address == 1) seen += static_cast<char>(events[i].value);
    check(chip, seen == text, "a UART1 recebe \"" + text + "\" (chegou \"" + seen + "\")");
    check(chip, !stops.empty() && stops.front() > start + 9 * bit && stops.front() < start + 10 * bit && stops.size() <= 6,
          "o guest para no fim do primeiro byte e poucas vezes depois (" + std::to_string(stops.size()) + ")");

    // O reset do digital solta os pads; o dominio do RTC fica.
    board.write(chip.gpio + 0x20, 1u << 18);
    board.write(board.adapter->guestInterface().digital_reset_address, 1);
    check(chip, !gpio->isOutputEnabled(18), "o reset do digital solta os pads");
}

} // namespace

int main() {
    std::fprintf(stderr, "=== EspFamilyAdapterTest ===\n");
    for (const Chip& chip : kChips) {
        try {
            testChip(chip);
        } catch (const std::exception& error) {
            check(chip, false, std::string("excecao: ") + error.what());
        }
    }
    std::fprintf(stderr, "\n%s\n", failures ? (std::to_string(failures) + " verificacao(oes) falharam").c_str() : "Todos passaram");
    return failures ? 1 : 0;
}
