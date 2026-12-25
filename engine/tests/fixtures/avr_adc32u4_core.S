/* Own twelve-channel electrical ADC/IRQ fixture, no vendor runtime.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <avr/io.h>
#ifndef ADC_CHANNEL
#define ADC_CHANNEL 0
#endif
#ifndef ADC_FREE
#define ADC_FREE 1
#endif
#if ADC_CHANNEL < 8
#define ADC_MUX ADC_CHANNEL
#define ADC_EXT 0
#define ADC_DISABLE DIDR0
#define ADC_MASK (1 << ADC_CHANNEL)
#define ADC_PIN PINF
#else
#define ADC_MUX (ADC_CHANNEL - 8)
#define ADC_EXT 32
#define ADC_DISABLE DIDR2
#define ADC_MASK (1 << (ADC_CHANNEL - 8))
#if ADC_CHANNEL < 11
#define ADC_PIN PIND
#else
#define ADC_PIN PINB
#endif
#endif
.text
.global entry
entry:
    rjmp main
.org ADC_vect_num * 4
    rjmp adc_isr
.org 0x100
main:
    ldi r16, 0x40
    out _SFR_IO_ADDR(DDRC), r16
    ldi r18, 0
    ldi r30, 0x20
    ldi r31, 1
    ldi r16, ADC_MASK
    sts _SFR_MEM_ADDR(ADC_DISABLE), r16
    ldi r16, ADC_EXT
    sts _SFR_MEM_ADDR(ADCSRB), r16
    ldi r16, 0x40 | ADC_MUX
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
    in r22, _SFR_IO_ADDR(ADC_PIN)
    sts 0x112, r22
    subi r18, 255
    sts 0x110, r18
    ldi r16, 0x40
    out _SFR_IO_ADDR(PINC), r16
    reti
