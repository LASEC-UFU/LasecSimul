/* STM32F4 DMA v2 register/FIFO model, independently implemented from RM0090.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_ST_DMA_H
#define LQEMU_ST_DMA_H
#include "lqemu/tick_clock.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct LqStDmaStream {
    uint32_t cr,ndtr,par,m0ar,m1ar,fcr,reload;
    uint32_t source,destination,loaded,stored;
    uint8_t fifo[16],count,flags;
    bool draining,stopping;
} LqStDmaStream;
typedef struct LqStDmaPort {uint8_t stream,remaining;bool write;} LqStDmaPort;
typedef struct LqStDma {
    LqTickClock clock;
    LqStDmaStream stream[8];
    uint8_t requests[8]; /* channel request levels for each stream */
    LqStDmaPort port[2]; /* memory/peripheral grants; remaining includes next beat */
    unsigned controller;
    bool clocked,held_reset;
} LqStDma;
/* The caller enforces chip-specific DMA reachability, alignment and image
 * permissions. Failed bus accesses must have no memory side effect. The model
 * reports TEIF and stops that stream; other streams continue. */
typedef struct LqStDmaBus {
    void *opaque;
    bool (*read)(void *,uint32_t address,unsigned size,uint32_t *value,uint64_t at_ns);
    bool (*write)(void *,uint32_t address,unsigned size,uint32_t value,uint64_t at_ns);
    bool (*peripheral_read)(void *,unsigned stream,unsigned channel,uint32_t address,unsigned size,uint32_t *value,uint64_t at_ns);
    bool (*peripheral_write)(void *,unsigned stream,unsigned channel,uint32_t address,unsigned size,uint32_t value,uint64_t at_ns);
} LqStDmaBus;
/* DMA1/2 request-driven P2M/M2P and DMA2 memory-to-memory. FIFO with all thresholds,
 * 8/16/32-bit packing, PINC/MINC/PINCOS, eight streams, PL/stream arbitration,
 * HT/TC/TE flags, W1C, software stop/flush, gate and reset. M2M forces PFCTRL low
 * and DMDIS high. Peripheral modes include direct mode (MSIZE forced to PSIZE),
 * circular reload, double-buffer target swaps/updates, INCR4/8/16 port grants
 * and FEIF for incompatible FIFO/burst sizes. Peripheral flow control is not
 * accepted. Incomplete final packed words refuse configuration;
 * an interrupted partial word is flushed with nominal zero padding.
 * Timing is NOMINAL: one beat/port/HCLK, no CPU bus contention or wait states;
 * M2M alternates fill/drain except while finishing a committed source burst.
 * P2M/M2P can use both ports concurrently, including on the same stream.
 * A burst retains its port until all beats finish, even after request drops
 * or a software stop. Tail/flush leftovers use single beats. Direct mode
 * forces burst fields off. Invalid non-incrementing/circular configurations
 * refuse; a full burst crossing 1 KiB or the address-space end makes advance
 * refuse without bus/state effects (silicon AHB error behavior is not modeled).
 * Destination beats precede source beats at the same timestamp.
 * No silicon latency/CDC equivalence is claimed. HCLK is at most 1 GHz. */
bool lq_st_dma_init(LqStDma *,unsigned controller,uint64_t origin,uint64_t hz_num,uint64_t hz_den);
bool lq_st_dma_deadline(const LqStDma *,uint64_t *at_ns);
/* Never skip a published deadline: returning false leaves model/bus untouched.
 * At the deadline execute at most one beat per port, with exact at_ns callbacks.
 * Register operations and clock plans require advance() through their timestamp
 * first. Clock plans themselves never invoke the bus or change memory. */
bool lq_st_dma_advance(LqStDma *,uint64_t now_ns,LqStDmaBus);
bool lq_st_dma_clock(LqStDma *,uint64_t now_ns,uint64_t hz_num,uint64_t hz_den,bool gate,bool reset);
bool lq_st_dma_read(const LqStDma *,uint32_t offset,uint32_t *value);
bool lq_st_dma_write(LqStDma *,uint32_t offset,uint32_t value);
bool lq_st_dma_irq(const LqStDma *,unsigned stream);
/* Publish a complete channel-level snapshot AFTER advance() at the accepted
 * timestamp. No bus action or clock advancement occurs here. A new request is
 * served on a future HCLK edge, never retroactively at its publication time. */
bool lq_st_dma_requests(LqStDma *,const uint8_t levels[8]);
#ifdef __cplusplus
}
#endif
#endif
