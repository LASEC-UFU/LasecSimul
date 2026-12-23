// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
namespace lasecsimul::mcu::lqemu {
// Private adapter lifetime capability for fixed-clock peripherals. Starting
// an epoch does not imply native dynamic-clock support or change the plugin ABI.
// Owner thread, under the component lock, before CPU prepare and after retirement.
class CheckedEpochSource {
public:
    virtual ~CheckedEpochSource()=default;
    virtual void startCheckedEpoch(uint64_t originNs)=0;
    virtual void stopCheckedEpoch()=0;
};
}
