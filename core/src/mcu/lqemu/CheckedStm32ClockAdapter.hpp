// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "lasecsimul/IMcuAdapter.hpp"
#include <memory>
#include <span>
namespace lasecsimul::mcu::lqemu {
// Explicit nominal HSI/HSE/PLL profile. Requires clock-capable rational provider.
std::unique_ptr<IMcuAdapter> makeCheckedStm32ClockAdapter(std::span<const uint8_t> descriptor);
}
