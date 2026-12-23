/* Own C byte logic and GPIO corpus for the electrical Core component.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <avr/io.h>
volatile unsigned char inputs[2]={0xa5,0x3c};
volatile unsigned char results[7];
__attribute__((noinline)) void transform(unsigned char a,unsigned char b)
{
    results[0]=a&b;results[1]=a|b;results[2]=a^b;
    results[3]=a&0x5a;results[4]=a|0xa5;results[5]=(unsigned char)~a;
    results[6]=(unsigned char)((a>>4)|(a<<4));
}
int main(void)
{
    transform((unsigned char)(inputs[0]^*(volatile unsigned char*)0x110),inputs[1]);
    DDRB=0x20;PORTB=(unsigned char)(results[6]^0x20);
    for(;;)__asm__ volatile("nop");
}
