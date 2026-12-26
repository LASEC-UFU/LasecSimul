// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "CheckedMemorySource.hpp"
#include "lqemu/memory.h"
#include <thread>
namespace lasecsimul::mcu::lqemu {
/** Direct shared-image bus, no MMIO/debug backdoor. Little-endian 8/16/32-bit
 * aligned accesses obey the image permissions. It never resizes backing.
 * Binding is transactional. Foreign-thread accesses refuse; release is a
 * terminal owner operation after successful native CPU retirement. */
class CheckedMemoryBus final {
    std::unique_ptr<LqMemory,decltype(&lq_memory_destroy)> m_bus{nullptr,lq_memory_destroy};
    std::vector<CheckedMemoryRegion> m_regions;
    std::vector<CheckedMemoryRange> m_writes;
    std::thread::id m_owner;
    CheckedMemorySource::AccessGuard m_accessGuard;
public:
    void setAccessGuard(CheckedMemorySource::AccessGuard);
    // Preflight before a peripheral starts an operation that might touch RAM.
    // Safe under component/Core locks: a guard must not wait or call the CPU.
    void guardAccess(bool writing) const;
    void bind(std::span<const CheckedMemoryRegion>);
    void release() noexcept;
    bool bound() const {return bool(m_bus);}
    // No guard invocation or invalidation drain: safe for input preparation.
    bool inputWindowReady() const;
    LqMemStatus read(uint32_t address,unsigned size,uint32_t& value);
    LqMemStatus write(uint32_t address,unsigned size,uint32_t value);
    std::vector<CheckedMemoryRange> takeWrites();
};
}
