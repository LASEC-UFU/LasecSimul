/* Own finite ATmega328P Timer2 model, synchronous clock profile.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_AVR_TIMER2_H
#define LQ_AVR_TIMER2_H
#include <stdbool.h>
#include <stdint.h>
typedef struct LqAvrTimer2 {
    uint64_t cycle;
    uint16_t phase;
    uint8_t control_a,control_b,counter,ocr[2],active[2],prior[2],flags,mask,gtccr;
    bool down,block_compare,hold;
} LqAvrTimer2;
int lq_avr_timer2_init(LqAvrTimer2*,const char*);
int lq_avr_timer2_advance(LqAvrTimer2*,uint64_t);
int lq_avr_timer2_read(void*,uint16_t,uint64_t,uint8_t*);
int lq_avr_timer2_write(void*,uint16_t,uint8_t,uint64_t);
int lq_avr_timer2_irqs(const LqAvrTimer2*,uint64_t*);
int lq_avr_timer2_accept_irq(LqAvrTimer2*,unsigned,uint64_t);
int lq_avr_timer2_deadline(const LqAvrTimer2*,uint64_t*);
/* Modes 0/1/2/3/7; phase-correct TOP=255, CTC/fast TOP=OCR2A.
 * Internal /1,/8,/32,/64,/128,/256,/1024. Free prescaler, PSRASY/TSM;
 * caller splits the shared GTCCR request and commits all timers atomically.
 * OCR buffering, TCNT compare suppression, W1C and actual-entry IRQ ACK.
 * ASSR synchronous readback has no busy bits. AS2/EXCLK, COM/OC pads,
 * variable-TOP phase-correct mode 5 and power reduction are unsupported.
 * Digital compare/buffer phase follows the tested Timer1 convention, without
 * a physical bus certificate. Every failed operation preserves state/output.
 * Long advances are bounded by a few 8-bit orbits, not the elapsed duration. */
#endif
