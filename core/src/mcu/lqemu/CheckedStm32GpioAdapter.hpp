// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "lasecsimul/IMcuAdapter.hpp"
namespace lasecsimul::mcu::lqemu {
// Explicit GPIO-only bring-up profile. Ports/reset values/pins are constructed
// from the descriptor; no legacy adapter or external QEMU. Clock is supplied
// by the fixed-frequency CPU descriptor. RCC/AF/EXTI/NRST are not implemented.
// Unsupported peripheral accesses fault rather than impersonating a full SoC.
std::unique_ptr<IMcuAdapter> makeCheckedStm32GpioAdapter(std::span<const uint8_t> descriptor);
// GPIO plus SYSCFG EXTICR and EXTI interrupt lines 0..15. Still no RCC/AF.
std::unique_ptr<IMcuAdapter> makeCheckedStm32ExtiAdapter(std::span<const uint8_t> descriptor);
}
