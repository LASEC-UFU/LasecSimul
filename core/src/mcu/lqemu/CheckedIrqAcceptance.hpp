// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
namespace lasecsimul::mcu::lqemu {
// Optional board capability. The owner invokes it after a committed CPU entry
// at accepted Core time, outside native callbacks and the Scheduler mutex.
class CheckedIrqAcceptance {
public:
    virtual ~CheckedIrqAcceptance()=default;
    virtual void acceptCheckedIrq(uint32_t line,uint64_t acceptedNs)=0;
};
}
