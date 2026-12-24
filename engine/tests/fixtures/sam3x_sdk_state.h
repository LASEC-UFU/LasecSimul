/* Shared test result layout; not part of the MCU or plugin ABI.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_SAM3X_SDK_STATE_H
#define LQEMU_SAM3X_SDK_STATE_H
#include <stdint.h>
typedef struct Sam3xSdkState {
    uint32_t magic, initialized, zero, initial_clock, system_clock, computed_clock;
    uint32_t vtor, pio_irqs, pio_status, pads, pio_ipsr, ticks, tick_ipsr, error;
} Sam3xSdkState;
#define SAM3X_SDK_MAGIC UINT32_C(0x53414d33)
#define SAM3X_SDK_INITIALIZED UINT32_C(0x13579bdf)
#endif
