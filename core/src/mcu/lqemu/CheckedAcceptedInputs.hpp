// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
namespace lasecsimul::mcu::lqemu {
// Private Core capability. Runs only after the electrical step was accepted
// and converged, under Core/component locks. Must never call the native CPU.
class CheckedAcceptedInputs {
public:
    virtual ~CheckedAcceptedInputs()=default;
    virtual bool usesAcceptedInputs() const=0;
    virtual bool acceptInputs(uint64_t atNs)=0; // true: recompute module wakeups
};
}
