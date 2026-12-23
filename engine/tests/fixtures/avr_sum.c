/* Compiler-generated AVR smoke corpus, no CRT or peripheral assumptions.
 * SPDX-License-Identifier: GPL-3.0-or-later */
void entry(void)
{
    unsigned char n=*(volatile unsigned char*)0x101,sum=0;
    do {sum=(unsigned char)(sum+n);n=(unsigned char)(n-1);}while(n);
    *(volatile unsigned char*)0x100=sum;
    __asm__ volatile(".word 0xffff"); /* explicit unsupported sentinel */
    for(;;)__asm__ volatile("nop");
}
