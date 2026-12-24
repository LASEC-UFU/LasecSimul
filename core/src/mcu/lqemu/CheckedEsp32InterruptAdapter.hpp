// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "lasecsimul/IMcuAdapter.hpp"
#include <array>
#include <functional>
namespace lasecsimul::mcu::lqemu {
// Owner-serialized SoC slice. Software/matrix interrupts, with an optional
// simple GPIO/IO_MUX domain. No clock/reset/Flash/boot device implied.
// Both adapters in a retained two-core group share this peripheral domain.
class CheckedEsp32InterruptGroup final {
public:
    struct State;
    struct Access {uint64_t atNs;uint32_t address,value;unsigned cpu;bool write;std::array<uint32_t,2> outputs;};
    struct Snapshot {uint32_t software;std::array<uint32_t,2> outputs;unsigned boundMask;};
    enum class Peripherals {Interrupts,InterruptsAndGpio};
    explicit CheckedEsp32InterruptGroup(std::span<const uint8_t> descriptor,Peripherals=Peripherals::Interrupts);
    // Optional owner-only diagnostics; callback must not invoke a native CPU
    // or mutate the peripheral. Empty by default, no per-access log storage.
    void observe(std::function<void(const Access&)>);
    Snapshot snapshot() const;
private:
    std::shared_ptr<State> m_state;
    friend std::unique_ptr<IMcuAdapter> makeCheckedEsp32InterruptAdapter(std::shared_ptr<CheckedEsp32InterruptGroup>,unsigned);
};
std::unique_ptr<IMcuAdapter> makeCheckedEsp32InterruptAdapter(std::shared_ptr<CheckedEsp32InterruptGroup>,unsigned core);
}
