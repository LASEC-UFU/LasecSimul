// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "lasecsimul/IMcuAdapter.hpp"
namespace lasecsimul::mcu::lqemu {
std::unique_ptr<IMcuAdapter> makeCheckedStm32CaptureAdapter(std::span<const uint8_t> descriptor);
}
