/* Own BusFault escalation/precise metadata exercise for block-size comparison.
 * SPDX-License-Identifier: GPL-3.0-or-later */
.syntax unified
.cpu cortex-m4
.thumb
.section .text
.word 0x2001f000
.word reset + 1
.word handler + 1
.word handler + 1
.org 0x100
.global reset
reset:
    ldr r0, =0x60000000
    ldr r1, [r0]
    b .
.ltorg
.org 0x200
handler:
    ldr r0, =0xe000ed28
    ldr r1, [r0]
    ldr r2, =0x20000000
    str r1, [r2]
    ldr r0, =0xe000ed38
    ldr r1, [r0]
    str r1, [r2, #4]
    ldr r0, =0xe000ed2c
    ldr r1, [r0]
    str r1, [r2, #8]
    mrs r1, ipsr
    str r1, [r2, #12]
    wfi
    b .
.ltorg
