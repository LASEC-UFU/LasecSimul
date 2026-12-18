/* Synchronous frame resolution. SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_SPI_H
#define LQEMU_SPI_H
#include <stdbool.h>
#include <stdint.h>
typedef enum LqSpiSelect { LQ_SPI_ALWAYS, LQ_SPI_ACTIVE_LOW, LQ_SPI_ACTIVE_HIGH } LqSpiSelect;
typedef uint32_t (*LqSpiTransfer)(void *, uint32_t);
typedef void (*LqSpiSelectChanged)(void *, bool);
typedef struct LqSpiTarget {
    void *opaque;
    LqSpiTransfer transfer;
    LqSpiSelect polarity;
    bool level;
    bool raw; /* target owns its selection rules */
} LqSpiTarget;
typedef struct LqSpiFrame {
    uint32_t output, input;
    unsigned responders;
} LqSpiFrame;
/* A frame is resolved synchronously: no allocation, timing changes or host I/O.
 * Compatibility wired-OR response; electrical contention is a separate concern.
 * Caller enumerates targets in its deterministic device order. */
void lq_spi_frame_begin(LqSpiFrame *, uint32_t);
void lq_spi_frame_target(LqSpiFrame *, const LqSpiTarget *);
/* Calls the hook with the old stored state still visible, then stores new level. */
bool lq_spi_set_level(bool *, bool, LqSpiSelectChanged, void *);
#endif
