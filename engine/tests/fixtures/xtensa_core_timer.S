/* Own checked circuit/CCOMPARE fixture. SPDX-License-Identifier: GPL-3.0-or-later */
.section .literal,"a"
.align 4
.Lgpio: .word 0x40000000
.Lvec: .word CODE_BASE
.section .text.entry,"ax"
.global _start,output_store,timer_zero,timer_compare
.begin no-transform
_start:
    movi a2,0
    wsr a2,PS
    rsync
    l32r a3,.Lgpio
    l32r a4,.Lvec
    wsr a4,VECBASE
    movi a2,1
output_store:
    s32i a2,a3,0
    movi a2,0
timer_zero:
    wsr a2,CCOUNT
    movi a2,1000
timer_compare:
    wsr a2,CCOMPARE0
    movi a2,64
    wsr a2,INTENABLE
    waiti 0
    j .
.section .text.vector,"ax"
.global handler_read,handler_echo
handler_read:
    l32i a2,a3,4
handler_echo:
    s32i a2,a3,8
    waiti 0
    j .
.end no-transform
.section .data
    .word 0x11223344
.section .bss
    .space 4
