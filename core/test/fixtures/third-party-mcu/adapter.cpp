// Standalone example of a separately built MCU adapter using only the published C ABI.
#include "lasecsimul/mcu_abi.h"

#include <cstdint>

namespace {
struct DemoAdapter {};

LsdnMcuAdapter* create(void*, const LsdnMcuHostApi*) {
    return reinterpret_cast<LsdnMcuAdapter*>(new DemoAdapter{});
}

LsdnQemuLaunchSpec buildLaunchArgs(LsdnMcuAdapter*, const char*) {
    static const char* args[] = {"qemu-system-thirdparty", "-M", "thirdparty-demo", nullptr};
    return {"qemu-system-thirdparty", args, 3};
}

uint32_t getMemoryRegions(LsdnMcuAdapter*, LsdnMemoryRegion* out, uint32_t capacity) {
    if (out && capacity) out[0] = {0x1000, 0x10FF, LSDN_MODULE_GPIO, 0};
    return 1;
}

uint32_t getPinMap(LsdnMcuAdapter*, LsdnPinMapping* out, uint32_t capacity) {
    if (out && capacity) out[0] = {"P0", LSDN_MODULE_GPIO, 0, 0};
    return 1;
}

uint32_t createModules(LsdnMcuAdapter*, LsdnQemuModuleHandle*, uint32_t) {
    return 0; // Declarative adapter: valid ABI mode, no chip-specific register decoder.
}

void destroy(LsdnMcuAdapter* adapter) {
    delete reinterpret_cast<DemoAdapter*>(adapter);
}

const LsdnMcuVTable vtable = {create, buildLaunchArgs, getMemoryRegions, getPinMap, createModules, destroy};
}

extern "C" LSDN_EXPORT const LsdnMcuVTable* lsdn_get_mcu_vtable(uint32_t* major, uint32_t* minor) {
    if (major) *major = LSDN_MCU_ABI_VERSION_MAJOR;
    if (minor) *minor = 0; // Exercise forward-compatible loading of a pre-optional-slot plugin.
    return &vtable;
}
