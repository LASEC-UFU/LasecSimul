/* STM32F4 debug registers, independent MCU IP.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_DBGMCU_H
#define LQEMU_DBGMCU_H
#include "lqemu/memory.h"
typedef struct LqDbgMcu {
    LqMmioDevice device;
    LqRegister registers[4];
} LqDbgMcu;
/* The caller owns both objects; initialize on a fresh, unmapped bus.
 * Debug freeze bits are stored; freezing individual devices is not modeled. */
LqMemStatus lq_dbgmcu_map(LqMemory *, LqDbgMcu *, uint32_t base, uint32_t identity);
#endif
