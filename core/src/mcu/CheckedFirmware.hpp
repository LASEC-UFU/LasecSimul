// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>
namespace lasecsimul::mcu {
/** Explicit experimental CPU-library image. Backing allocations cannot be
 * resized until retirement. Board MMIO/pins still come from IMcuAdapter.
 * This describes an already loaded image, not an ELF/raw-file decoder. */
struct CheckedFirmware {
    struct Mapping {
        uint32_t base;std::shared_ptr<std::vector<uint8_t>> bytes;unsigned access;
        // Alternative descriptor-owned allocation (including shared aliases).
        std::shared_ptr<void> owner;void* host=nullptr;uint32_t size=0;
    };
    std::filesystem::path library;
    std::string model;
    std::vector<uint8_t> descriptor;
    std::vector<Mapping> memory;
};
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
};
}
