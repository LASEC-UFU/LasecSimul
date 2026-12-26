// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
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
    using AccessGuard=std::function<void(bool writing)>;
    virtual ~CheckedMemorySource()=default;
    /** Optional private-probe barrier, installed before binding. A supporting
     * source calls it before exposing/mutating memory, before its controller
     * starts a transaction, and before draining invalidations. A rejection
     * throws, never becomes a guest bus error. Legacy sources return false
     * and cannot certify this capability. Actual ownership remains unchanged. */
    virtual bool setCheckedMemoryAccessGuard(AccessGuard) {return false;}
    /** Pure owner metadata query. True certifies only this controller's bound,
     * guarded bus with no pending write invalidations. It does not certify
     * other holders of the storage, native CPU timing or a future deadline.
     * Combine with the peripheral deadline and keep other owners unknown. */
    virtual bool checkedMemoryInputReady() const {return false;}
    virtual void bindCheckedMemory(std::span<const CheckedMemoryRegion>)=0;
    virtual std::vector<CheckedMemoryRange> takeCheckedMemoryWrites()=0;
    virtual void releaseCheckedMemory() noexcept=0;
};
}
