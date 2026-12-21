// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "lasecsimul/IMcuAdapter.hpp"
namespace lasecsimul::mcu::lqemu {
// RCC enables/resets for GPIO and SYSCFG at nominal HSI 16 MHz.
// PLL/source/divider changes are refused until native clock rebase is wired.
std::unique_ptr<IMcuAdapter> makeCheckedStm32RccAdapter(std::span<const uint8_t> descriptor);
}
