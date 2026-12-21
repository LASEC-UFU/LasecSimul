// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <optional>
namespace lasecsimul::mcu::lqemu {
// Private checked-backend capability; does not extend the plugin ABI.
// All methods run on the owner under the component lock. Native frequency
// application must happen between prepare/finish, OUTSIDE that lock.
class CheckedClockSource {
public:
    struct Request {uint64_t token,hz;bool nativeChange;};
    virtual ~CheckedClockSource()=default;
    virtual bool requiresCheckedClock() const=0;
    virtual void startClock(uint64_t /*originNs*/) {}
    virtual bool clockBoundaryPending() const=0;
    virtual std::optional<Request> prepareClock(uint64_t at)=0;
    virtual void finishClock(uint64_t token,bool success)=0;
    virtual void stopClock()=0;
};
}
