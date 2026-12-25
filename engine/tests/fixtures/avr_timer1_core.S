/* Own deterministic Timer1 interrupt circuit, no vendor runtime.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <avr/io.h>
#ifndef TIMER1_MODE
#define TIMER1_MODE 4
#endif
#if TIMER1_MODE == 4
#define IRQ_VECTOR TIMER1_COMPA_vect_num
#define IRQ_MASK 2
#define COUNTER_START 0
#else
#define IRQ_VECTOR TIMER1_OVF_vect_num
#define IRQ_MASK 1
#if TIMER1_MODE == 0
#define COUNTER_START 0xfff0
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
    ldi r16, TIMER1_MODE & 3
    sts _SFR_MEM_ADDR(TCCR1A), r16
    ldi r16, COUNTER_START >> 8
    sts _SFR_MEM_ADDR(TCNT1H), r16
    ldi r16, COUNTER_START & 255
    sts _SFR_MEM_ADDR(TCNT1L), r16
    ldi r16, 1
    sts _SFR_MEM_ADDR(OCR1AH), r16
    ldi r16, 0x23
    sts _SFR_MEM_ADDR(OCR1AL), r16
    ldi r16, IRQ_MASK
    sts _SFR_MEM_ADDR(TIMSK1), r16
    ldi r16, 2 | ((TIMER1_MODE & 4) << 1)
    sts _SFR_MEM_ADDR(TCCR1B), r16
    sei
    nop
loop:
    rjmp loop
timer_isr:
    subi r18, 255
    sts 0x110, r18
    lds r20, _SFR_MEM_ADDR(TCNT1L)
    lds r21, _SFR_MEM_ADDR(TCNT1H)
    sts 0x111, r20
    sts 0x112, r21
    ldi r16, 0x20
    out _SFR_IO_ADDR(PINB), r16
    reti
