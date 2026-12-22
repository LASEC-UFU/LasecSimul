/* Nominal STM32F4 USART v1 asynchronous register/line model (RM0090).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_ST_USART_H
#define LQEMU_ST_USART_H
#include "lqemu/tick_clock.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct LqStUsart {
    /* Four input ticks per PCLK cycle represent quarter-bit sample positions,
     * including the center of a half stop bit with an odd BRR divider. */
    LqTickClock clock;
    uint32_t sr,brr,cr1,cr2,cr3;
    uint16_t rdr,tdr,tx_bits,tx_data,rx_data;
    uint32_t tx_units,rx_units;
    uint64_t tx_remaining,rx_remaining,tx_sequence;
    unsigned tx_slots,tx_slot,tx_stops,rx_bits,rx_index,rx_stage,rx_stops;
    bool clocked,held_reset,sr_read,tdr_full,idle_pending;
    bool tx_active,tx_idle,tx_level,rx_active,rx_valid,rx_level,rx_parity,rx_error;
} LqStUsart;
/* 8/9-bit words, parity (7/8 data bits), OVER8/OVER16, 0.5/1/1.5/2 stops,
 * TX idle preamble, TDR/shift double buffer, TXE/TC/RXNE/ORE/FE/PE and IRQ.
 * RX uses one nominal center sample, not silicon majority/noise/CDC behavior.
 * No IDLE, break/LIN, wakeup, synchronous clock, smartcard, IrDA, flow control,
 * or GTPR. DMA requests follow DMAT/TXE and DMAR/RXNE independently.
 * Unsupported controls refuse instead of silently degrading.
 * Format/BRR changes during an active frame refuse. UE=0 aborts serial work;
 * disabling TE lets the current frame finish, disabling RE aborts reception.
 * Gate pauses serial progress; the oscillator phase continues. Reset clears
 * registers and rebinds input without inventing a start edge. */
bool lq_st_usart_init(LqStUsart *,uint64_t origin_ns,uint64_t pclk_num,uint64_t pclk_den);
bool lq_st_usart_advance(LqStUsart *,uint64_t now_ns);
bool lq_st_usart_clock(LqStUsart *,uint64_t now_ns,uint64_t pclk_num,uint64_t pclk_den,bool gate,bool reset);
bool lq_st_usart_read(LqStUsart *,uint32_t offset,uint64_t now_ns,uint32_t *);
bool lq_st_usart_write(LqStUsart *,uint32_t offset,uint32_t value,uint64_t now_ns);
/* Accepted line snapshot only. A new binding primes its current level. A pad
 * change exactly at a sample timestamp is ordered after that sample. */
bool lq_st_usart_input(LqStUsart *,bool valid,bool high,uint64_t now_ns);
bool lq_st_usart_deadline(const LqStUsart *,uint64_t *at_ns);
bool lq_st_usart_irq(const LqStUsart *);
bool lq_st_usart_tx_enabled(const LqStUsart *);
bool lq_st_usart_tx_level(const LqStUsart *);
bool lq_st_usart_dma_request(const LqStUsart *,bool transmit);
/* Only DR transfers; width 1 truncates to 8 bits, width 2/4 carries 9 bits.
 * Refusals preserve state and output; DR side effects match CPU accesses.
 * DMA completion is independent of the USART's final serial TC flag. */
bool lq_st_usart_dma_read(LqStUsart *,unsigned width,uint64_t now_ns,uint32_t *);
bool lq_st_usart_dma_write(LqStUsart *,unsigned width,uint32_t value,uint64_t now_ns);
#ifdef __cplusplus
}
#endif
#endif
