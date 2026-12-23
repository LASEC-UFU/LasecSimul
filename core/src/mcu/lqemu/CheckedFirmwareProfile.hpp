// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <span>
namespace lasecsimul::mcu::lqemu {
// Private adapter capability: validate the CPU/image before board mutation.
// No model names or register knowledge are added to McuComponent.
class CheckedFirmwareProfile {
public:
    virtual ~CheckedFirmwareProfile()=default;
    virtual bool acceptsCheckedDescriptor(std::span<const uint8_t>) const=0;
    virtual bool independentCheckedSessions() const {return false;}
};
}
