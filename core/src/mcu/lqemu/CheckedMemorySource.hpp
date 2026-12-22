// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>
namespace lasecsimul::mcu::lqemu {
struct CheckedMemoryRegion {
    uint32_t base,size;unsigned access;void* host;std::shared_ptr<void> owner;
};
struct CheckedMemoryRange {uint32_t address;size_t size;};
/** Private peripheral-memory binding. The Scheduler owner calls every method.
 * Binding retains storage through successful native retirement. No method may
 * enter the native CPU or run guest code. Writes occur at accepted Core time;
 * the runtime drains invalidations outside Core/component locks before run.
 * A controller must additionally enforce its own bus-master reachability
 * rules (for example STM32 DMA cannot access CCM just because the CPU can). */
class CheckedMemorySource {
public:
    virtual ~CheckedMemorySource()=default;
    virtual void bindCheckedMemory(std::span<const CheckedMemoryRegion>)=0;
    virtual std::vector<CheckedMemoryRange> takeCheckedMemoryWrites()=0;
    virtual void releaseCheckedMemory() noexcept=0;
};
}
