/* Own deterministic Timer2 interrupt circuit, no vendor runtime.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <avr/io.h>
#ifndef TIMER2_MODE
#define TIMER2_MODE 2
#endif
#if TIMER2_MODE == 2
#define IRQ_VECTOR TIMER2_COMPA_vect_num
#define IRQ_MASK 2
#define COUNTER_START 0
#else
#define IRQ_VECTOR TIMER2_OVF_vect_num
#define IRQ_MASK 1
#if TIMER2_MODE == 0
#define COUNTER_START 0xf0
#else
#define COUNTER_START 0
#endif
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
    ldi r16, TIMER2_MODE & 3
    sts _SFR_MEM_ADDR(TCCR2A), r16
    ldi r16, COUNTER_START & 255
    sts _SFR_MEM_ADDR(TCNT2), r16
    ldi r16, 0x23
    sts _SFR_MEM_ADDR(OCR2A), r16
    ldi r16, IRQ_MASK
    sts _SFR_MEM_ADDR(TIMSK2), r16
    ldi r16, 3
    sts _SFR_MEM_ADDR(TCCR2B), r16
    sei
    nop
loop:
    rjmp loop
timer_isr:
    subi r18, 255
    sts 0x110, r18
    lds r20, _SFR_MEM_ADDR(TCNT2)
    ldi r21, 0
    sts 0x111, r20
    sts 0x112, r21
    ldi r16, 0x20
    out _SFR_IO_ADDR(PINB), r16
    reti
