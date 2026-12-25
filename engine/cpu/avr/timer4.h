/* Own synchronous ATmega32U4 Timer4, half-CPU-cycle timeline.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_AVR_TIMER4_H
#define LQ_AVR_TIMER4_H
#include <stdbool.h>
#include <stdint.h>
typedef struct LqAvrTimer4Domain {
    uint64_t half;
    uint16_t phase,counter,ocr[4],active[4];
    uint8_t control[5],flags;
    bool down,block_compare;
} LqAvrTimer4Domain;
typedef struct LqAvrTimer4Write {uint64_t at;uint16_t address,value;} LqAvrTimer4Write;
typedef struct LqAvrTimer4 {
    uint64_t half;
    LqAvrTimer4Domain logic,visible;
    LqAvrTimer4Write writes[16];
    uint16_t ocr[4];
    uint8_t control[5],high,mask,pending;
} LqAvrTimer4;
int lq_avr_timer4_init(LqAvrTimer4*,const char*);
int lq_avr_timer4_advance(LqAvrTimer4*,uint64_t half);
int lq_avr_timer4_read(void*,uint16_t,uint64_t half,uint8_t*);
int lq_avr_timer4_write(void*,uint16_t,uint8_t,uint64_t half);
int lq_avr_timer4_irqs(const LqAvrTimer4*,uint64_t*);
int lq_avr_timer4_accept_irq(LqAvrTimer4*,unsigned,uint64_t half);
int lq_avr_timer4_deadline(const LqAvrTimer4*,uint64_t* half);
/* Half cycles, NOT the Timer0/1/2/3 cycle API. CK=16 MHz in the Core profile.
 * Nominal synchronous input/output synchronization each takes three halves.
 * CPU control/OCR readback is immediate; TCNT and flags use delayed state.
 * Counter clock uses the falling CK epoch; prescaler is independent/free.
 * Normal, fast PWM and phase/frequency-correct counter/buffer modes, OCR4C
 * TOP=3..1023 (reset 255), fifteen /1..16384 taps, PSR4, TC4H shared by all
 * five 10-bit registers, TCNT write forces up and blocks the next compare.
 * W1C and delayed actual-entry ACK, IRQ lines 37/38/39/40 (reset excluded).
 * PWM enable on any channel selects PWM counting/buffering; TLOCK batches
 * all compare buffers at the next PWM boundary after release. Normal writes
 * are immediate in the synchronized domain. Deadline may expose an input
 * transition before a visible flag transition. Long advances are bounded.
 * Fixed 16-write synchronization queue exceeds a physical CPU's pending
 * bus writes; excessive synthetic same-time traffic refuses with ENOSPC.
 * COM/pads, dead time, inversion, PWM6, enhanced mode, fault protection,
 * asynchronous PLL/clock changes and power reduction remain unsupported.
 * The modeled synchronization phase requires a physical hardware oracle;
 * this is a digital contract, not a silicon timing certificate. MAX reserved.
 * Every failure preserves the entire state and read output.
 */
#endif
