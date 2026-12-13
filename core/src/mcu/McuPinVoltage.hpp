#pragma once

#include <cstdint>

namespace lasecsimul::mcu {

/** A tensao resolvida do no' de um pino do MCU (ver McuComponent::applyNodeVoltages). */
struct McuPinVoltage {
    uint32_t pin = 0;
    double volts = 0.0;
};

} // namespace lasecsimul::mcu
