/* Own finite synchronous Timer1 counter/IRQ model, not an OC-pin model.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_AVR_TIMER1_H
#define LQ_AVR_TIMER1_H
#include <stdbool.h>
#include <stdint.h>
typedef struct LqAvrTimer1 {
    uint64_t cycle;
    uint16_t phase,counter,ocr[3],active[3],prior[3],capture;
    uint8_t control_a,control_b,flags,mask,temp,gtccr,channels,unit,irq[5];
    bool down,block_compare,hold;
} LqAvrTimer1;
int lq_avr_timer1_init(LqAvrTimer1*,const char*);
/* Timer3 is a separate 32U4 instance of this counter engine. Every non-init
 * operation uses that instance's native register map and interrupt vectors;
 * no Timer1 address aliases or shared TEMP/state are introduced. */
int lq_avr_timer3_init(LqAvrTimer1*,const char*);
int lq_avr_timer1_advance(LqAvrTimer1*,uint64_t);
int lq_avr_timer1_read(void*,uint16_t,uint64_t,uint8_t*);
int lq_avr_timer1_write(void*,uint16_t,uint8_t,uint64_t);
int lq_avr_timer1_irqs(const LqAvrTimer1*,uint64_t*);
int lq_avr_timer1_accept_irq(LqAvrTimer1*,unsigned,uint64_t);
int lq_avr_timer1_deadline(const LqAvrTimer1*,uint64_t*);
/* Explicit accepted capture edge; pin mux/noise filter are not implemented. */
int lq_avr_timer1_capture(LqAvrTimer1*,bool rising,uint64_t);
/* Modes 0..7: normal, phase-correct fixed 8/9/10-bit, CTC OCR1A and fast
 * fixed 8/9/10-bit. Internal /1,/8,/64,/256,/1024; shared TEMP on writes,
 * TCNT/ICR read latch, direct OCR read, W1C and actual-entry acknowledgment.
 * GTCCR is exposed here for atomic synchronization with Timer0 by the caller.
 * COM outputs, external T1, ICNC, modes 8..15 and fixed-PWM counter writes
 * above TOP are refused. This bounded policy is not a silicon trap claim.
 * Phase compare flags use the old counter (one-clock compare pipeline);
 * buffer transfer occurs on reaching TOP, overflow on reaching BOTTOM.
 * Fast PWM buffer/overflow occur on TOP->BOTTOM. No physical bus certificate.
 * Failed operations preserve the complete model and output parameter. */
#endif
