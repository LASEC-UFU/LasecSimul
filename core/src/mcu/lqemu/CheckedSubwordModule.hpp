// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
namespace lasecsimul::mcu::lqemu {
// Optional private capability. Unselected modules retain word-only MMIO.
class CheckedSubwordModule {
public:
    virtual ~CheckedSubwordModule()=default;
    virtual bool supportsCheckedWidth(uint64_t address,unsigned size,bool write) const=0;
    virtual uint32_t readCheckedWidth(uint64_t address,unsigned size,uint64_t acceptedNs)=0;
    virtual void writeCheckedWidth(uint64_t address,uint32_t value,unsigned size,uint64_t acceptedNs)=0;
};
}
