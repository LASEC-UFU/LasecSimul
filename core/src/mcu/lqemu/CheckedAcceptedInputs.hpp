// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <optional>
namespace lasecsimul::mcu::lqemu {
// Private Core capability. Runs only after the electrical step was accepted
// and converged, under Core/component locks. Must never call the native CPU.
class CheckedAcceptedInputs {
public:
    virtual ~CheckedAcceptedInputs()=default;
    virtual bool usesAcceptedInputs() const=0;
    virtual bool acceptInputs(uint64_t atNs)=0; // true: recompute module wakeups
    // Optional strict interval for external values consumed by acceptInputs.
    // A returned deadline promises those values cannot change before it; the
    // producer must revoke the promise before publishing a mutation. Unknown
    // by default: peripheral register deadlines alone do not prove that the
    // electrical solver inputs are stable.
    virtual std::optional<uint64_t> acceptedInputsStableUntil(uint64_t atNs) const {
        (void)atNs;return std::nullopt;
    }
};
}
