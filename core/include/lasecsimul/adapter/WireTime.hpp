/* Contas de instantes dos motores de fio (UartWire, SpiWire, I2cWire), com LSDN_QEMU_MODULE_NO_WAKEUP como "nunca". */
#pragma once

#include <cstdint>

#include "lasecsimul/mcu_abi.h"

namespace lasecsimul::adapter {

inline uint64_t addDelayNs(uint64_t nowNs, uint64_t delayNs) {
    if (delayNs > LSDN_QEMU_MODULE_NO_WAKEUP - nowNs) return LSDN_QEMU_MODULE_NO_WAKEUP;
    return nowNs + delayNs;
}

inline uint64_t delayUntilNs(uint64_t dueNs, uint64_t nowNs) {
    if (dueNs == LSDN_QEMU_MODULE_NO_WAKEUP) return LSDN_QEMU_MODULE_NO_WAKEUP;
    return dueNs <= nowNs ? 0 : dueNs - nowNs;
}

} // namespace lasecsimul::adapter
