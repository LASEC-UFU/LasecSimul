/* Timer0 internal-clock counter/IRQ slice for the finite AVR lab profiles.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LQ_AVR_TIMER0_H
#define LQ_AVR_TIMER0_H
#include <stdbool.h>
#include <stdint.h>

typedef struct LqAvrTimer0 {
    uint64_t cycle;
    uint16_t phase; /* free-running synchronous prescaler, modulo 1024 */
    uint8_t control_a,control_b,counter,ocr[2],active[2],flags,mask,gtccr;
    uint8_t irq[3]; /* overflow, compare A, compare B; reset vector excluded */
    bool block_compare;
} LqAvrTimer0;
int lq_avr_timer0_init(LqAvrTimer0*,const char* model);
int lq_avr_timer0_advance(LqAvrTimer0*,uint64_t cycle);
int lq_avr_timer0_read(void*,uint16_t address,uint64_t cycle,uint8_t*);
int lq_avr_timer0_write(void*,uint16_t address,uint8_t,uint64_t cycle);
/* Levels are flag & mask, independent of SREG.I. Query has no side effects. */
int lq_avr_timer0_irqs(const LqAvrTimer0*,uint64_t* lines);
/* Only actual CPU entry acknowledges one source; unrelated lines are refused. */
int lq_avr_timer0_accept_irq(LqAvrTimer0*,unsigned line,uint64_t cycle);
/* Absolute CPU cycle of the next newly set flag. UINT64_MAX means none within
 * the representable domain. Read-only; may be used for accepted-time wakeups. */
int lq_avr_timer0_deadline(const LqAvrTimer0*,uint64_t* cycle);
/* Supported: modes 0,2,3,7; internal /1,/8,/64,/256,/1024; W1C; GTCCR
 * PSRSYNC/TSM; compare suppression after TCNT write; buffered fast PWM OCR.
 * COM outputs, phase-correct modes, external T0 and PSRASY return ENOTSUP.
 * The caller supplies monotonic CPU-clock edges (not wall time). Reset origin,
 * pin mux, power reduction, other timers sharing the prescaler and physical
 * bus phases belong to chip integration and are not certified by this API.
 * Failed operations leave state and output unchanged. No hidden allocation. */
#endif
