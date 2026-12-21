/* Owned CPU construction metadata. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_CHIP_CPU_H
#define LQEMU_CHIP_CPU_H
#include "lqemu/chip.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct LqChipCpuConfig {
    char model[64], architecture[32];
    uint32_t format, reset_hz, external_irqs, priority_bits;
} LqChipCpuConfig;
/* Validates the entire immutable image and copies CPU metadata into independent
 * caller storage. No XML, allocation, native CPU headers or retained pointers.
 * Refusal preserves output. Old formats report priority_bits=0 (unspecified);
 * consumers must not silently invent that topology when constructing a CPU. */
bool lq_chip_cpu_config(const void *, size_t, LqChipCpuConfig *);
#ifdef __cplusplus
}
#endif
#endif
