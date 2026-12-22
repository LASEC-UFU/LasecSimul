/* LQEMU memory/MMIO engine. Independent implementation; no QEMU source or
 * headers are included. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_MEMORY_H
#define LQEMU_MEMORY_H
#include "lqemu/cpu.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct LqMemory LqMemory;
typedef enum LqMemStatus {
    LQ_MEM_OK = 0, LQ_MEM_ARGUMENT, LQ_MEM_CONFLICT, LQ_MEM_NO_MEMORY,
    LQ_MEM_UNMAPPED, LQ_MEM_DENIED, LQ_MEM_ALIGNMENT
} LqMemStatus;

/* MMIO callbacks receive the actual access width, unshifted value and write
 * mask, and the caller's exact CPU cycle. A bit-band write is one masked write,
 * never a read/modify/write that would accidentally trigger read side effects. */
typedef struct LqMmioDevice {
    uint32_t base, size;
    void *opaque;
    uint32_t (*read)(void *, uint32_t address, unsigned size, uint64_t cycle, LqMmioResult *);
    void (*write)(void *, uint32_t address, uint32_t value, uint32_t mask, unsigned size,
                  uint64_t cycle, LqMmioResult *);
} LqMmioDevice;

/* Generic registers bypass callbacks. Partial reads clear only the selected RC
 * bits; W1C/W1S operate only on bits selected by the write. Bits not in writable
 * are preserved. The driver owns each register instance and its storage. */
typedef struct LqRegister {
    uint32_t address, value, reset, writable, w1c, w1s, read_clear;
    unsigned width, access;
} LqRegister;

LqMemory *lq_memory_create(void);
void lq_memory_destroy(LqMemory *memory);
/* Mapping is a cold-path operation. RAM/ROM backing stays owned by the caller.
 * Direct/alias bases are 4 KiB aligned; lengths may end within a page.
 * Tail bytes beyond the declared length remain inaccessible. Direct tails
 * reserve their entire page against other mappings. MMIO may share a page,
 * but cannot share any byte. Mapping errors do not partially install regions. */
LqMemStatus lq_memory_map_direct(LqMemory *, uint32_t base, uint32_t size, void *host, unsigned access);
LqMemStatus lq_memory_map_alias(LqMemory *, uint32_t base, uint32_t size, uint32_t target);
LqMemStatus lq_memory_map_device(LqMemory *, const LqMmioDevice *device);
/* Remove this exact device and its register bindings atomically. Device base
 * and size must remain unchanged while mapped. Backing of other regions stays. */
LqMemStatus lq_memory_unmap_device(LqMemory *, const LqMmioDevice *device);
LqMemStatus lq_memory_map_register(LqMemory *, LqRegister *reg);
/* target size is in bytes; alias size is target size * 32. Two windows max.
 * Aligned word access only; writes use bit 0 of the supplied word. */
LqMemStatus lq_memory_map_bitband(LqMemory *, uint32_t alias, uint32_t target, uint32_t size);
LqMemStatus lq_memory_read(LqMemory *, uint32_t address, unsigned size, uint64_t cycle,
                         uint32_t *value, LqMmioResult *result);
LqMemStatus lq_memory_write(LqMemory *, uint32_t address, uint32_t value, unsigned size,
                          uint64_t cycle, LqMmioResult *result);
/* Direct host pointer for the CPU's fast path. No MMIO access or callback. */
void *lq_memory_host(LqMemory *, uint32_t address, size_t size, unsigned access);
/* Side-effect-free physical translation for a CPU adapter. On OK, host is a
 * direct pointer or NULL for MMIO/bit-band. No register read/clear or callback
 * occurs. A direct result remains valid only while the mapping stays intact.
 * MPU/CPU privilege checks remain the CPU adapter's responsibility. */
LqMemStatus lq_memory_translate(LqMemory *, uint32_t address, size_t size, unsigned access, void **host);
void lq_register_reset(LqRegister *reg);
#ifdef __cplusplus
}
#endif
#endif
