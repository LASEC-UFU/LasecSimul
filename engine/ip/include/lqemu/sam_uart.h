/* Original nominal SAM3X/A UART model, datasheet Rev C chapter 34.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQEMU_SAM_UART_H
#define LQEMU_SAM_UART_H
#include "lqemu/tick_clock.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct LqSamUart {
    LqTickClock clock;
    uint32_t mr,brgr,imr,status;
    uint16_t tx_bits;
    uint8_t rhr,thr,rx_data,rx_completed;
    unsigned tx_slot,tx_slots,rx_stage,rx_index;
    uint64_t tx_remaining,rx_remaining,tx_sequence,rx_sequence;
    bool clocked,tx_enabled,rx_enabled,tx_disable,rx_disable;
    bool thr_full,tx_active,tx_high,rx_active,rx_valid,rx_high;
    bool rx_parity,rx_error;
} LqSamUart;
/* Normal asynchronous mode: 8 data bits, 1 stop, even/odd/space/mark/no
 * parity, BRGR 1..65535, THR/shift buffering, RHR and sticky errors/IRQ.
 * Inactive PDC only: zero pointers/counters, disable commands, zero PTSR.
 * Enabling PDC, nonzero descriptors, test/echo modes and reserved controls
 * refuse transactionally. Word accesses only; WO reads/RO writes refuse.
 * RX uses nominal midpoint samples, qualifies a low start at 8*CD MCK ticks;
 * no silicon synchronizer, analog noise, break recovery or majority filter.
 * Gate freezes serial counters while the MCK oscillator phase continues.
 * Live MCK changes preserve phase/counts; active MR/BRGR changes refuse.
 * RXDIS/TXDIS drain existing work; resets abort immediately. THR writes
 * while a disable is pending refuse. Reset commands take precedence over
 * simultaneous enable commands. Overrun retains the latest received byte
 * (physical retention oracle remains outstanding).
 * UTXD is nominal mark-high when idle/disabled, held at its level when gated.
 * Call deadline/advance at each boundary to observe every wire transition. */
bool lq_sam_uart_init(LqSamUart *,uint64_t origin,uint64_t mck_hz);
bool lq_sam_uart_advance(LqSamUart *,uint64_t now);
bool lq_sam_uart_clock(LqSamUart *,bool gate,uint64_t mck_hz,uint64_t now);
bool lq_sam_uart_read(LqSamUart *,uint32_t offset,unsigned size,uint32_t *,uint64_t now);
bool lq_sam_uart_write(LqSamUart *,uint32_t offset,unsigned size,uint32_t,uint64_t now);
/* New binding primes the line without inventing an edge. A sample at exactly
 * now precedes the supplied edge. Loss of binding aborts a receive frame. */
bool lq_sam_uart_input(LqSamUart *,bool valid,bool high,uint64_t now);
bool lq_sam_uart_deadline(const LqSamUart *,uint64_t *at);
bool lq_sam_uart_irq(const LqSamUart *);
bool lq_sam_uart_tx_level(const LqSamUart *);
#ifdef __cplusplus
}
#endif
#endif
