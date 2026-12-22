/* GPIO-only Cortex-M4 bring-up, no RCC/PLL/AF dependency.
 * SPDX-License-Identifier: GPL-3.0-or-later */
.syntax unified
.cpu cortex-m4
.thumb
.section .text
#ifndef STACK_TOP
#define STACK_TOP 0x2001f000
#endif
.word STACK_TOP
.word reset + 1
.org 0x100
.global reset
reset:
    ldr r0, =0x40020000
    movs r1, #1
    str r1, [r0, #0]
    str r1, [r0, #24]
    ldr r2, [r0, #16]
    ldr r3, =0x20000000
    str r2, [r3]
    movs r1, #2
    str r1, [r0, #20]
    ldr r1, =0x10001
    str r1, [r0, #24]
    wfi
    b .
.ltorg
