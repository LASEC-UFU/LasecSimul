/* Own fixed-cycle IRQ circuit fixture. No Arduino/vendor runtime.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <avr/io.h>
#ifndef TIMER_MODE
#define TIMER_MODE 2
#endif
#if TIMER_MODE == 2 || TIMER_MODE == 7
#define IRQ_VECTOR TIMER0_COMPA_vect_num
#define IRQ_MASK 2
#else
#define IRQ_VECTOR TIMER0_OVF_vect_num
#define IRQ_MASK 1
#endif
.text
.global entry
entry:
    rjmp main
.org IRQ_VECTOR * 4
    rjmp timer_isr
.org 0x100
main:
    ldi r16, 0x20
    out _SFR_IO_ADDR(DDRB), r16
    ldi r18, 0
    ldi r16, 31
    out _SFR_IO_ADDR(OCR0A), r16
#ifdef BAD_TIMER
    ldi r16, 0x80
#else
    ldi r16, TIMER_MODE & 3
#endif
    out _SFR_IO_ADDR(TCCR0A), r16
    ldi r16, IRQ_MASK
    sts _SFR_MEM_ADDR(TIMSK0), r16
    ldi r16, 2 | ((TIMER_MODE & 4) << 1)
    out _SFR_IO_ADDR(TCCR0B), r16
    sei
    nop
loop:
    rjmp loop
timer_isr:
    subi r18, 255
    sts 0x110, r18
    ldi r16, 0x20
    out _SFR_IO_ADDR(PINB), r16
    reti
