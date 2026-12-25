/* Own 10-bit Timer4 ISR firmware, separate native vector per profile.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <avr/io.h>
#ifndef TIMER4_PROFILE
#define TIMER4_PROFILE 0
#endif
#if TIMER4_PROFILE == 0
#define VECTOR TIMER4_OVF_vect_num
#define MASK 4
#elif TIMER4_PROFILE == 1
#define VECTOR TIMER4_COMPA_vect_num
#define MASK 64
#elif TIMER4_PROFILE == 2
#define VECTOR TIMER4_COMPD_vect_num
#define MASK 128
#else
#define VECTOR TIMER4_COMPB_vect_num
#define MASK 32
#endif
#if TIMER4_PROFILE == 1 || TIMER4_PROFILE == 2
#define PWM_A 3
#define PWM_D 1
#else
#define PWM_A 0
#define PWM_D 0
#endif
#if TIMER4_PROFILE == 2
#define WGM_D 1
#else
#define WGM_D 0
#endif
.text
.global entry
entry:
    rjmp main
.org VECTOR * 4
    rjmp handler
.org 0x100
main:
    ldi r16, 0x20
    out _SFR_IO_ADDR(DDRB), r16
    ldi r18, 0
    ldi r30, 0x20
    ldi r31, 1
    ldi r16, 1
    sts _SFR_MEM_ADDR(TC4H), r16
    ldi r16, 255
    sts _SFR_MEM_ADDR(OCR4C), r16
    ldi r16, 1
    sts _SFR_MEM_ADDR(OCR4A), r16
    ldi r16, 44
    sts _SFR_MEM_ADDR(OCR4B), r16
    ldi r16, 255
    sts _SFR_MEM_ADDR(OCR4D), r16
    ldi r16, 0
    sts _SFR_MEM_ADDR(TC4H), r16
    sts _SFR_MEM_ADDR(TCNT4), r16
    ldi r16, PWM_A
    sts _SFR_MEM_ADDR(TCCR4A), r16
    ldi r16, PWM_D
    sts _SFR_MEM_ADDR(TCCR4C), r16
    ldi r16, WGM_D
    sts _SFR_MEM_ADDR(TCCR4D), r16
    ldi r16, MASK
    sts _SFR_MEM_ADDR(TIMSK4), r16
    ldi r16, 0x47
    sts _SFR_MEM_ADDR(TCCR4B), r16
    sei
    nop
spin:
    rjmp spin
handler:
    lds r20, _SFR_MEM_ADDR(TCNT4)
    lds r21, _SFR_MEM_ADDR(TC4H)
    st Z+, r20
    st Z+, r21
    in r22, _SFR_IO_ADDR(TIFR4)
    sts 0x112, r22
    subi r18, 255
    sts 0x110, r18
    ldi r16, 0x20
    out _SFR_IO_ADDR(PINB), r16
    reti
