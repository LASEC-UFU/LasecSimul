// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "lasecsimul/IMcuAdapter.hpp"
namespace lasecsimul::mcu::lqemu {
// Dynamic RCC profile plus descriptor-backed internal-clock update/counter timers.
std::unique_ptr<IMcuAdapter> makeCheckedStm32TimerAdapter(std::span<const uint8_t> descriptor);
}
