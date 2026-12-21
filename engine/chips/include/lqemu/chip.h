/* Compiled chip descriptors, formats 1/2/3. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_CHIP_H
#define LQEMU_CHIP_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define LQ_CHIP_NONE UINT32_MAX
#define LQ_CHIP_SECTIONS 10u
typedef enum LqChipSection {
    LQ_CHIP_CPU = 1, LQ_CHIP_MEMORY, LQ_CHIP_CLOCK, LQ_CHIP_PERIPHERAL,
    LQ_CHIP_IRQ, LQ_CHIP_DMA, LQ_CHIP_PIN, LQ_CHIP_REGISTER, LQ_CHIP_PARAMETER, LQ_CHIP_SOURCE
} LqChipSection;

/* The caller owns the immutable image throughout the lifetime of the view.
 * No allocation, XML parsing, pointer fixups or global state. Invalid images
 * leave the output cleared. All accessors return NULL/0 on invalid indices. */
typedef struct LqChipView {
    const uint8_t *image;
    size_t size;
    uint32_t strings, string_bytes, name, version;
    struct { uint32_t offset, count, stride; } sections[LQ_CHIP_SECTIONS];
} LqChipView;

bool lq_chip_open(LqChipView *view, const void *image, size_t size);
uint32_t lq_chip_count(const LqChipView *view, LqChipSection section);
const uint8_t *lq_chip_record(const LqChipView *view, LqChipSection section, uint32_t index);
uint32_t lq_chip_word(const uint8_t *record, unsigned word);
const char *lq_chip_string(const LqChipView *view, uint32_t offset);
const char *lq_chip_name(const LqChipView *view);
#ifdef __cplusplus
}
#endif
#endif
