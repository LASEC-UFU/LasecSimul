/* Own IRQ/ADC electrical circuit, no vendor runtime.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <avr/io.h>
#ifndef ADC_FREE
#define ADC_FREE 1
#endif
.text
.global entry
entry:
    rjmp main
.org ADC_vect_num * 4
    rjmp adc_isr
.org 0x100
main:
    ldi r16, 0x20
    out _SFR_IO_ADDR(DDRB), r16
    ldi r18, 0
    ldi r30, 0x20
    ldi r31, 1
    ldi r16, 1
    sts _SFR_MEM_ADDR(DIDR0), r16
    ldi r16, 0x40
    sts _SFR_MEM_ADDR(ADMUX), r16
    ldi r16, 0xcf | (ADC_FREE * 0x20)
    sts _SFR_MEM_ADDR(ADCSRA), r16
    sei
    nop
loop:
    rjmp loop
adc_isr:
    lds r20, _SFR_MEM_ADDR(ADCL)
    lds r21, _SFR_MEM_ADDR(ADCH)
    st Z+, r20
    st Z+, r21
    in r22, _SFR_IO_ADDR(PINC)
    sts 0x112, r22
    subi r18, 255
    sts 0x110, r18
    ldi r16, 0x20
    out _SFR_IO_ADDR(PINB), r16
    reti
