/* Included after the real gdbstub dispatcher; retain its original source.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/main-loop.h"
#include "registers.h"

static int lq_tcg_register_wire(CPUState *cpu, unsigned reg, GByteArray **wire)
{
    if (!cpu || current_cpu != cpu || !qemu_cpu_is_self(cpu) || !bql_locked() ||
        qatomic_read(&cpu->running) || !cpu->gdb_regs) {
        return -EINVAL;
    }
    if (reg > INT_MAX || reg >= cpu->gdb_num_regs) {
        return -ENOENT;
    }
    GByteArray *bytes = g_byte_array_new();
    int count = gdb_read_register(cpu, bytes, reg);
    int status = !count ? -ENOENT : count != bytes->len ? -EIO :
                 count != 4 && count != 8 ? -ENOTSUP : 0;
    if (status) {
        g_byte_array_unref(bytes);
        return status;
    }
    *wire = bytes;
    return 0;
}

int lq_tcg_gdb_get_le(CPUState *cpu, unsigned reg, uint64_t *value, unsigned *bits)
{
    if (!value || !bits) {
        return -EINVAL;
    }
    GByteArray *bytes;
    int status = lq_tcg_register_wire(cpu, reg, &bytes);
    if (status) {
        return status;
    }
    uint64_t decoded = 0;
    for (unsigned i = 0; i < bytes->len; ++i) {
        decoded |= (uint64_t)bytes->data[i] << (i * 8);
    }
    *value = decoded;
    *bits = bytes->len * 8;
    g_byte_array_unref(bytes);
    return 0;
}

int lq_tcg_gdb_set_le(CPUState *cpu, unsigned reg, uint64_t value)
{
    GByteArray *previous;
    int status = lq_tcg_register_wire(cpu, reg, &previous);
    if (status) {
        return status;
    }
    unsigned width = previous->len;
    g_byte_array_unref(previous);
    if (width == 4 && value > UINT32_MAX) {
        return -ERANGE;
    }
    uint8_t bytes[8];
    for (unsigned i = 0; i < width; ++i) {
        bytes[i] = value >> (i * 8);
    }
    int written = gdb_write_register(cpu, bytes, reg);
    return written == width ? 0 : !written ? -ENOTSUP : -EIO;
}
