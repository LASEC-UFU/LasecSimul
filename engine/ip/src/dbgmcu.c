/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/dbgmcu.h"
#include <string.h>
LqMemStatus lq_dbgmcu_map(LqMemory *memory, LqDbgMcu *ip, uint32_t base, uint32_t identity)
{
    static const uint32_t writable[] = {0, 0x000000e7, 0x06e01dff, 0x00070003};
    if (!memory || !ip || base % 4 || base > UINT32_MAX - 15) return LQ_MEM_ARGUMENT;
    memset(ip, 0, sizeof(*ip));
    ip->device.base = base;
    ip->device.size = 16;
    LqMemStatus status = lq_memory_map_device(memory, &ip->device);
    if (status != LQ_MEM_OK) return status;
    for (unsigned i = 0; i < 4; ++i) {
        LqRegister *reg = &ip->registers[i];
        reg->address = base + i * 4;
        reg->width = 32;
        reg->access = LQ_ACCESS_READ | LQ_ACCESS_WRITE;
        reg->writable = writable[i];
        reg->value = reg->reset = i ? 0 : identity;
        status = lq_memory_map_register(memory, reg);
        if (status != LQ_MEM_OK) return status;
    }
    return LQ_MEM_OK;
}
