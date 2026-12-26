// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>
namespace lasecsimul {class QemuModule;}
namespace lasecsimul::mcu {
class CheckedMemoryStorage;
namespace lqemu {struct CheckedServiceBinding;}
/** Explicit experimental CPU-library image. Backing allocations cannot be
 * resized until retirement. Board MMIO/pins still come from IMcuAdapter.
 * This describes an already loaded image, not an ELF/raw-file decoder. */
struct CheckedFirmware {
    struct Mapping {
        uint32_t base;std::shared_ptr<std::vector<uint8_t>> bytes;unsigned access;
        // Alternative descriptor-owned allocation (including shared aliases).
        std::shared_ptr<void> owner;void* host=nullptr;uint32_t size=0;
        // Alternative encapsulated storage. No bytes/owner/host may accompany it.
        std::shared_ptr<CheckedMemoryStorage> managed{};uint32_t managedRegion=0;
    };
    std::filesystem::path library;
    std::string model;
    std::vector<uint8_t> descriptor;
    std::vector<Mapping> memory;
    // Assigned by the owner's shared-service group loader, never by a file.
    std::shared_ptr<const lqemu::CheckedServiceBinding> serviceBinding;
    // Direct static Xtensa ELF entry after CPU reset, preserving every PC bit.
    // This does not provision ROM/Flash boot or imply ESP-IDF board support.
    std::optional<uint32_t> entryPoint;
};
struct CheckedMcuLaunch {uint32_t componentIndex;CheckedFirmware image;};
/** Core-only lifetime boundary; public component headers need no CPU/QEMU ABI. */
class CheckedMcuRuntime {
public:
    virtual ~CheckedMcuRuntime()=default;
    virtual bool running() const=0;
    virtual bool failed() const=0;
    virtual int stop()=0;
    virtual int irq(unsigned,bool)=0;
    virtual uint64_t positionNs() const=0;
    virtual std::string logs() const=0;
    virtual bool usesAcceptedInputs() const {return false;}
    virtual void acceptInputs(uint64_t) {}
    virtual bool publishAcceptedInputWindow(uint64_t) {return false;}
    virtual void noteInputVoltages(QemuModule*,std::span<const uint32_t>,std::span<const double>) {}
    virtual void noteModuleChange() {}
    virtual bool reusableService() const {return false;}
    virtual bool independentSessionRetired() const {return false;}
};
}
