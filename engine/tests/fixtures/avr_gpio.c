/* Own digital output smoke, standard CRT, no Arduino framework.
 * SPDX-License-Identifier: GPL-3.0-or-later */
int main(void)
{
    *(volatile unsigned char*)0x24=0x20;
    *(volatile unsigned char*)0x25=0x20;
    *(volatile unsigned char*)0x25=0;
    __asm__ volatile(".word 0xffff");
    for(;;)__asm__ volatile("nop");
}
