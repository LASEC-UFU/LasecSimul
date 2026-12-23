/* Own fixed-cycle circuit fixture, no Arduino framework or vendor CRT.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <avr/io.h>
.text
.global entry
entry:
    ldi r16, 0x20
    out _SFR_IO_ADDR(DDRB), r16
    out _SFR_IO_ADDR(PORTB), r16
    nop
    nop
    in r17, _SFR_IO_ADDR(PINB)
    sts 0x110, r17
    ldi r18, 0
    out _SFR_IO_ADDR(PORTB), r18
    nop
    in r17, _SFR_IO_ADDR(PINB)
    sts 0x111, r17
    out _SFR_IO_ADDR(PINB), r16
    nop
    in r17, _SFR_IO_ADDR(PINB)
    sts 0x112, r17
loop:
    rjmp loop
