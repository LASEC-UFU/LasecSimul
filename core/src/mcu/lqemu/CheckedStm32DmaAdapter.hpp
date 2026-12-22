// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "CheckedStm32GpioAdapter.hpp"
namespace lasecsimul::mcu::lqemu {
// Descriptor-selected nominal DMA2 M2M profile, with owned memory bus and IRQs.
std::unique_ptr<IMcuAdapter> makeCheckedStm32DmaAdapter(std::span<const uint8_t> descriptor);
}
