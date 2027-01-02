// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <optional>
namespace lasecsimul::mcu::lqemu {
// Optional private capability. Unselected modules retain word-only MMIO.
class CheckedSubwordModule {
public:
    virtual ~CheckedSubwordModule()=default;
    virtual bool supportsCheckedWidth(uint64_t address,unsigned size,bool write) const=0;
    virtual uint32_t readCheckedWidth(uint64_t address,unsigned size,uint64_t acceptedNs)=0;
    /** Pure counterpart for lookahead reads. A returned value promises that
     * readCheckedWidth() can be replayed at the accepted timestamp and return
     * this same value without intervening model changes. */
    virtual std::optional<uint32_t> previewCheckedReadWidth(uint64_t,unsigned,uint64_t) {return std::nullopt;}
    virtual void writeCheckedWidth(uint64_t address,uint32_t value,unsigned size,uint64_t acceptedNs)=0;
};
}
