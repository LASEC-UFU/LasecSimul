// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "lasecsimul/IMcuAdapter.hpp"
namespace lasecsimul::mcu::lqemu {
// Explicit 5 V, GPIO-only lab profile for the two finite AVR CPU descriptors.
// Logical port names PBn..PFn; not an Arduino board/pin-mux/fuse claim.
// No external QEMU launch, IRQ controller, synchronizer or alternate functions.
std::unique_ptr<IMcuAdapter> makeCheckedAvrGpioAdapter(std::span<const uint8_t> descriptor);
}
