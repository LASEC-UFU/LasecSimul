#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>

#include "plugins/GlobalPluginCache.hpp"
#include "plugins/PluginRuntime.hpp"

int main() {
#ifndef THIRD_PARTY_MCU_ADAPTER_PATH
#error "CMake must provide the independently built fixture adapter path"
#endif
    const std::filesystem::path path = THIRD_PARTY_MCU_ADAPTER_PATH;
    if (!std::filesystem::exists(path)) {
        std::fprintf(stderr, "FAIL: standalone adapter artifact missing: %s\n", path.string().c_str());
        return 1;
    }

    try {
        lasecsimul::plugins::GlobalPluginCache cache;
        auto module = cache.loader().loadMcuPlugin(path);
        if (!module || module->abiMinor() != 0) {
            std::fprintf(stderr, "FAIL: PluginLoader did not preserve the plugin's ABI minor\n");
            return 1;
        }
        cache.setActiveMcuModule("thirdparty.demo", module);
        lasecsimul::plugins::PluginRuntime runtime(cache);
        auto adapter = runtime.createMcuAdapter("thirdparty.demo");
        if (!adapter || std::string(adapter->chipId()) != "thirdparty.demo") {
            std::fprintf(stderr, "FAIL: PluginRuntime could not instantiate the standalone adapter\n");
            return 1;
        }
        const auto regions = adapter->memoryRegions();
        const auto pins = adapter->pinMap();
        const auto launch = adapter->buildLaunchArgs("firmware.bin");
        if (regions.size() != 1 || regions[0].start != 0x1000 || pins.size() != 1 ||
            pins[0].pinId != "P0" || launch.binary != "qemu-system-thirdparty" ||
            launch.args.size() != 3 || launch.args[2] != "thirdparty-demo" || !adapter->createModules().empty()) {
            std::fprintf(stderr, "FAIL: declarations did not cross the C ABI intact\n");
            return 1;
        }
        std::puts("PASS: separately built, ABI-minor-0 MCU adapter loaded and instantiated through production APIs");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL: %s\n", e.what());
        return 1;
    }
}
