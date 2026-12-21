/* RCC/gates/resets at nominal HSI. SPDX-License-Identifier: GPL-3.0-or-later */
.syntax unified
.cpu cortex-m4
.thumb
.section .text
.word 0x2001f000
.word reset + 1
.org 0x100
.global reset
reset:
    ldr r0, =0x40023800
#ifdef BAD_CLOCK
    ldr r1, =0x01000083
    str r1, [r0]
    b .
#else
    ldr r1, [r0, #48]
    movs r2, #1
    orrs r1, r2
    str r1, [r0, #48]
    ldr r3, =0x40020000
    movs r2, #1
    str r2, [r3]
    str r2, [r3, #24]
    ldr r2, =0x100000
    str r2, [r0, #48]
    movs r2, #0
    str r2, [r3, #20]
    ldr r2, [r3, #20]
    ldr r4, =0x20000000
    str r2, [r4]
    str r1, [r0, #48]
    movs r2, #1
    str r2, [r0, #16]
    str r2, [r3]
    str r2, [r3, #24]
    ldr r2, [r3]
    str r2, [r4, #4]
    movs r2, #0
    str r2, [r0, #16]
    movs r2, #1
    str r2, [r3]
    str r2, [r3, #24]
    ldr r2, [r3, #20]
    str r2, [r4, #8]
    wfi
    b .
#endif
.ltorg
