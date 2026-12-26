/* Own asynchronous ATmega328P USART0 / ATmega32U4 USART1, in CPU cycles.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_AVR_USART_H
#define LQ_AVR_USART_H
#include <stdbool.h>
#include <stdint.h>
typedef struct LqAvrUsart {
    uint64_t cycle,baud_due,tx_due,rx_due,tx_sequence,rx_sequence;
    uint16_t ubrr,tx_frame,tx_holding,tx_completed[2],rx_word,rx_fifo[2],rx_pending;
    uint8_t a,b,c,tx_slot,tx_slots,rx_stage,rx_bit,rx_vote,rx_ones,rx_error;
    uint8_t rx_errors[2],pending_error,rx_count,model; /* 0: 328P, 1: 32U4 */
    bool tx_enabled,tx_full,tx_active,rx_valid,rx_high,rx_pending_full;
} LqAvrUsart;
int lq_avr_usart_init(LqAvrUsart*,const char*);
int lq_avr_usart_advance(LqAvrUsart*,uint64_t);
int lq_avr_usart_read(void*,uint16_t,uint64_t,uint8_t*);
int lq_avr_usart_write(void*,uint16_t,uint8_t,uint64_t);
int lq_avr_usart_input(LqAvrUsart*,bool valid,bool high,uint64_t);
int lq_avr_usart_irqs(const LqAvrUsart*,uint64_t*);
int lq_avr_usart_accept_irq(LqAvrUsart*,unsigned,uint64_t);
int lq_avr_usart_deadline(const LqAvrUsart*,uint64_t*);
bool lq_avr_usart_tx_level(const LqAvrUsart*);
/* Asynchronous normal/U2X, 5/6/7/8/9 bits, no/even/odd parity, 1/2 TX stops.
 * RX votes at three central oversamples and checks only the first stop.
 * Two receive FIFO entries plus a waiting shift word; a new start discards
 * that waiting word when both entries are full, attaching DOR to the gap.
 * TX holding/shift buffers; writes with UDRE=0 are ignored. TX disable drains;
 * RX disable aborts/flushes immediately. RXC/UDRE are levels, TXC is W1C and
 * auto-cleared on IRQ acknowledgement. IRQ API excludes reset: 17/18/19
 * on 328P, 24/25/26 on 32U4. Register banks are 0xc0..0xc6 and 0xc8..0xce.
 * 32U4 UCSR1D reads zero and accepts only zero: CTS/RTS remain unsupported.
 * UBRRL reloads the baud generator; UBRRH preserves the current countdown.
 * Nominal TX begins immediately when enabled with data and an empty shifter.
 * Exact silicon TX launch phase, input synchronizer, break recovery and
 * physical clock/noise accuracy remain uncertified. A new input binding
 * primes without inventing an edge; samples at now precede an edge at now.
 * Synchronous/MSPI, MPCM, reserved formats and active format/rate changes
 * refuse transactionally. MAX is reserved; failure preserves state/output.
 * Observe each deadline to retain all wire edges. No allocation or host time.
 */
#endif
