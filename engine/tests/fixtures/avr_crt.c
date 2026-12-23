/* Own C payload; startup/data initialization supplied by pinned avr-libc.
 * SPDX-License-Identifier: GPL-3.0-or-later */
volatile unsigned char bias=3,zero;
int main(void)
{
    unsigned char n=*(volatile unsigned char*)0x110,sum=(unsigned char)(bias+zero);
    do{sum=(unsigned char)(sum+n);--n;}while(n);
    *(volatile unsigned char*)0x111=sum;
    __asm__ volatile(".word 0xffff");
    for(;;)__asm__ volatile("nop");
}
