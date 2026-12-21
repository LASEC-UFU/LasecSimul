// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "lasecsimul/IMcuAdapter.hpp"
namespace lasecsimul::mcu::lqemu {
// Explicit timer profile with descriptor-driven GPIO AF output producers.
std::unique_ptr<IMcuAdapter> makeCheckedStm32PwmAdapter(std::span<const uint8_t> descriptor);
}
