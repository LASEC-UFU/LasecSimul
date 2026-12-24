/* Own C corpus: pointer walks and a volatile 64-byte stack frame.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdint.h>
volatile uint8_t inputs[8] __attribute__((section(".noinit")));
volatile uint8_t outputs[9] __attribute__((section(".noinit")));
__attribute__((noinline)) uint8_t transform(const volatile uint8_t *src,volatile uint8_t *dst)
{
    volatile uint8_t frame[64];
    frame[0]=src[0];frame[31]=src[1];frame[62]=src[2];
    for(uint8_t n=8;n;n--){*dst++=(uint8_t)(*src++^0x5a);}
    frame[63]=(uint8_t)(frame[0]+frame[31]+frame[62]);
    return frame[63];
}
int main(void)
{
    outputs[8]=transform(inputs,outputs);
    __asm__ volatile(".word 0xffff"); /* explicit end of the own fixture */
    for(;;){}
}
