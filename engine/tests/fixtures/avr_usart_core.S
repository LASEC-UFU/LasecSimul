/* Own RX/UDRE/TX interrupt firmware, no SDK or host serial transport.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <avr/io.h>
.text
.global entry
entry:
    rjmp main
.org USART_RX_vect_num * 4
    rjmp receive
.org USART_UDRE_vect_num * 4
    rjmp transmit
.org USART_TX_vect_num * 4
    rjmp complete
.org 0x100
main:
    ldi r16, 1
    out _SFR_IO_ADDR(DDRD), r16
    ldi r30, 0x20
    ldi r31, 1
    ldi r18, 0
    ldi r19, 0
    ldi r21, 0
    ldi r16, 3
    sts _SFR_MEM_ADDR(UBRR0L), r16
    ldi r16, 6
    sts _SFR_MEM_ADDR(UCSR0C), r16
    ldi r16, 0xf8
    sts _SFR_MEM_ADDR(UCSR0B), r16
    sei
    nop
spin:
    rjmp spin
transmit:
    ldi r16, 0x55
    sbrc r18, 0
    ldi r16, 0xa6
    sts _SFR_MEM_ADDR(UDR0), r16
    subi r18, 255
    sts 0x113, r18
    cpi r18, 2
    brne sent
    lds r16, _SFR_MEM_ADDR(UCSR0B)
    andi r16, 0xdf
    sts _SFR_MEM_ADDR(UCSR0B), r16
sent:
    reti
receive:
    lds r20, _SFR_MEM_ADDR(UDR0)
    st Z+, r20
    subi r19, 255
    sts 0x110, r19
    reti
complete:
    subi r21, 255
    sts 0x112, r21
    reti
