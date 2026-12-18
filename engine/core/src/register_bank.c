/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/register_bank.h"
#include <stdlib.h>
#include <string.h>
struct LqRegisterBank {
    LqMemory *memory;
    LqMmioDevice device;
    size_t count;
    LqRegister *registers;
    bool owns_memory, mapped;
};
void lq_register_bank_destroy(LqRegisterBank *bank)
{
    if (!bank) return;
    if (bank->mapped && !bank->owns_memory) lq_memory_unmap_device(bank->memory, &bank->device);
    if (bank->owns_memory) lq_memory_destroy(bank->memory);
    free(bank->registers);
    free(bank);
}
LqRegisterBank *lq_register_bank_attach(LqMemory *memory, const LqChipView *view, const char *name)
{
    if (!memory || !view || !name) return NULL;
    LqChipView checked;
    if (!lq_chip_open(&checked, view->image, view->size)) return NULL;
    view = &checked;
    uint32_t owner = LQ_CHIP_NONE, count = 0;
    for (uint32_t i = 0; i < lq_chip_count(view, LQ_CHIP_PERIPHERAL); ++i) {
        const uint8_t *record = lq_chip_record(view, LQ_CHIP_PERIPHERAL, i);
        const char *candidate = lq_chip_string(view, lq_chip_word(record, 0));
        if (candidate && !strcmp(candidate, name)) { owner = i; break; }
    }
    if (owner == LQ_CHIP_NONE) return NULL;
    for (uint32_t i = 0; i < lq_chip_count(view, LQ_CHIP_REGISTER); ++i)
        count += lq_chip_word(lq_chip_record(view, LQ_CHIP_REGISTER, i), 0) == owner;
    if (!count) return NULL;
#if SIZE_MAX <= UINT32_MAX
    if (count > SIZE_MAX / sizeof(LqRegister)) return NULL;
#endif
    LqRegisterBank *bank = calloc(1, sizeof(*bank));
    if (!bank) return NULL;
    bank->registers = calloc(count, sizeof(LqRegister));
    if (!bank->registers) { free(bank); return NULL; }
    const uint8_t *device = lq_chip_record(view, LQ_CHIP_PERIPHERAL, owner);
    bank->count = count;
    bank->device.base = lq_chip_word(device, 3);
    bank->device.size = lq_chip_word(device, 4);
    bank->memory = memory;
    size_t index = 0;
    for (uint32_t i = 0; i < lq_chip_count(view, LQ_CHIP_REGISTER); ++i) {
        const uint8_t *record = lq_chip_record(view, LQ_CHIP_REGISTER, i);
        if (lq_chip_word(record, 0) != owner) continue;
        LqRegister *reg = &bank->registers[index++];
        reg->address = bank->device.base + lq_chip_word(record, 2);
        reg->width = lq_chip_word(record, 3);
        reg->value = reg->reset = lq_chip_word(record, 4);
        reg->access = lq_chip_word(record, 5);
        reg->writable = lq_chip_word(record, 6);
        if (view->version >= 2) {
            reg->w1c = lq_chip_word(record, 7);
            reg->w1s = lq_chip_word(record, 8);
            reg->read_clear = lq_chip_word(record, 9);
        }
    }
    if (lq_memory_map_device(bank->memory, &bank->device) != LQ_MEM_OK) goto fail;
    bank->mapped = true;
    /* The binary reader validated all register ranges/permissions/overlaps.
     * Device mapping allocated all cells already; register binding allocates
     * nothing and cannot fail unless these invariants were violated. */
    for (size_t i = 0; i < bank->count; ++i) {
        LqMemStatus status = lq_memory_map_register(bank->memory, &bank->registers[i]);
        if (status != LQ_MEM_OK) abort();
    }
    return bank;
fail:
    lq_register_bank_destroy(bank);
    return NULL;
}
LqRegisterBank *lq_register_bank_create(const LqChipView *view, const char *name)
{
    LqMemory *memory = lq_memory_create();
    if (!memory) return NULL;
    LqRegisterBank *bank = lq_register_bank_attach(memory, view, name);
    if (!bank) { lq_memory_destroy(memory); return NULL; }
    bank->owns_memory = true;
    return bank;
}
LqMemory *lq_register_bank_memory(LqRegisterBank *bank) { return bank ? bank->memory : NULL; }
uint32_t lq_register_bank_base(const LqRegisterBank *bank) { return bank ? bank->device.base : 0; }
void lq_register_bank_reset(LqRegisterBank *bank)
{
    if (bank) for (size_t i = 0; i < bank->count; ++i) lq_register_reset(&bank->registers[i]);
}
