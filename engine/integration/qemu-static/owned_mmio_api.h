/* Private active-owned-MMIO capability; no public checked ABI is replaced.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_OWNED_MMIO_API_H
#define LQ_OWNED_MMIO_API_H
#include <stdint.h>
typedef struct LqOwnedMmioApi {
    uint32_t struct_size,version;
    int (*irq_current)(uint32_t,uint32_t);
    int (*limit_current)(uint64_t);
} LqOwnedMmioApi;
typedef const LqOwnedMmioApi *(*LqOwnedMmioLookup)(uint32_t);
/* Operations refuse outside a quiescence-delimited RUN's active owned I/O
 * callback, under BQL, in a single M-profile instance with no live frame.
 * A trusted closed-domain caller owns the models and accounts timestamps.
 * Limit counts remaining units AFTER the current I/O instruction. */
#endif
