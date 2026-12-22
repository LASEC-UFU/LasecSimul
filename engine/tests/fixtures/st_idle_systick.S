/* Native SysTick plus observed ISR writes. SPDX-License-Identifier: GPL-3.0-or-later */
.syntax unified
.cpu cortex-m4
.thumb
.section .text
.word 0x20000ffc
.word reset + 1
.org 15*4
.word tick + 1
.org 0x100
.global reset
reset:
    ldr r4, =0xe000e010
    ldr r0, =(CPU_HZ / 100000 - 1)
    str r0, [r4, #4]
    movs r0, #0
    str r0, [r4, #8]
    movs r0, #7
    str r0, [r4]
wait:
    wfi
    b wait
.org 0x200
tick:
    ldr r0, =0x20000000
    ldr r1, [r0]
    adds r1, #1
    str r1, [r0]
    mrs r2, ipsr
    str r2, [r0, #4]
    ldr r2, =0x40000000
    str r1, [r2]
    bx lr
.ltorg
