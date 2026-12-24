// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "lasecsimul/IMcuAdapter.hpp"
#include <functional>
namespace lasecsimul::mcu::lqemu {
struct CheckedSam3xAccess {uint64_t atNs,hz;uint32_t address,value;bool write;};
// Nominal PMC/PIO/Flash wait-state bootstrap, with an explicit descriptor
// adding UPLL/USB device control, software ADC and UART PA8/A, PA9/A.
// UART monitor observes completed frames; receive injection is unavailable.
// PC0/ERASE, other A/B producers,
// filters, physical input synchronization, watchdog counting, programming,
// ROM/GPNVM and a complete Arduino Due startup remain separate gates.
// Optional owner-only observer must not mutate modules or call a native CPU.
// address UINT32_MAX denotes a committed native frequency change.
std::unique_ptr<IMcuAdapter> makeCheckedSam3xAdapter(std::span<const uint8_t>,
    std::function<void(const CheckedSam3xAccess&)> observer={});
}
