// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <functional>
namespace lasecsimul::mcu::lqemu {
// A shared peripheral has one electrical owner, independently of which CPU
// writes its registers. Notification may occur under component/Core locks;
// the sink only queues owner work and must never call a native CPU there.
// Binding survives Stop/Start of that owner's firmware. Removing the
// component detaches it; queued work must use a weak lifetime token.
class CheckedPinChanges {
public:
    virtual ~CheckedPinChanges()=default;
    virtual bool ownsCheckedPins() const=0;
    virtual void setCheckedPinChanges(std::function<void()> sink)=0;
};
}
