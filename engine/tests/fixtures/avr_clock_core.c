/* Own fractional millisecond clock at 16 MHz, not an Arduino framework port.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <avr/io.h>
#include <avr/interrupt.h>
volatile uint32_t milliseconds=0xfffe;
volatile uint8_t fraction=124;
ISR(TIMER0_OVF_vect)
{
    uint32_t m=milliseconds;
    uint8_t f=fraction;
    m+=1;f+=3;
    if(f>=125){f-=125;m+=1;}
    fraction=f;milliseconds=m;
    PINB=32;
}
__attribute__((noinline)) uint32_t clock_ms(void)
{
    uint8_t status=SREG;cli();
    uint32_t value=milliseconds;
    SREG=status;return value;
}
int main(void)
{
    DDRB=32;TCCR0A=3;TCCR0B=3;TIMSK0=1;sei();
    while(clock_ms()<0x10003UL){}
    PORTB=32;
    *(volatile uint8_t*)0x110=0xa5;
    for(;;)__asm__ volatile("nop");
}
