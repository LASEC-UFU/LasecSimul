// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <vector>
namespace lasecsimul::mcu::lqemu {
// Optional private capability for in-process adapters. The owner samples
// only accepted inputs, outside native callbacks and the Scheduler lock.
// Legacy adapter/plugin ABI and the generic Core headers stay unchanged.
class CheckedIrqSource {
public:
    struct CheckedIrq {uint32_t line;bool level;};
    virtual ~CheckedIrqSource()=default;
    virtual std::vector<CheckedIrq> sampleCheckedIrqs(uint64_t nowNs)=0;
};
}
