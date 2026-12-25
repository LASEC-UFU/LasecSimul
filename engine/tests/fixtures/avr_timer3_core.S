/* Own deterministic Timer3 interrupt circuit, no vendor runtime.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <avr/io.h>
#ifndef TIMER3_MODE
#define TIMER3_MODE 4
#endif
#if TIMER3_MODE == 4
#define IRQ_VECTOR TIMER3_COMPA_vect_num
#define IRQ_MASK 2
#define COUNTER_START 0
#else
#define IRQ_VECTOR TIMER3_OVF_vect_num
#define IRQ_MASK 1
#if TIMER3_MODE == 0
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
    ldi r16, TIMER3_MODE & 3
    sts _SFR_MEM_ADDR(TCCR3A), r16
    ldi r16, COUNTER_START >> 8
    sts _SFR_MEM_ADDR(TCNT3H), r16
    ldi r16, COUNTER_START & 255
    sts _SFR_MEM_ADDR(TCNT3L), r16
    ldi r16, 1
    sts _SFR_MEM_ADDR(OCR3AH), r16
    ldi r16, 0x23
    sts _SFR_MEM_ADDR(OCR3AL), r16
    ldi r16, IRQ_MASK
    sts _SFR_MEM_ADDR(TIMSK3), r16
    ldi r16, 2 | ((TIMER3_MODE & 4) << 1)
    sts _SFR_MEM_ADDR(TCCR3B), r16
    sei
    nop
loop:
    rjmp loop
timer_isr:
    subi r18, 255
    sts 0x110, r18
    lds r20, _SFR_MEM_ADDR(TCNT3L)
    lds r21, _SFR_MEM_ADDR(TCNT3H)
    sts 0x111, r20
    sts 0x112, r21
    ldi r16, 0x20
    out _SFR_IO_ADDR(PINB), r16
    reti
