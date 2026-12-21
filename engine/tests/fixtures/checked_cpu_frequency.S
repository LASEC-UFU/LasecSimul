/* Accounted MMIO clock changes, no RCC decoding in this bridge fixture.
 * SPDX-License-Identifier: GPL-3.0-or-later */
.syntax unified
.cpu cortex-m4
.thumb
.section .text
.word 0x2001f000
.word reset + 1
.org 0x100
.global reset
reset:
    ldr r0, =0x40000000
    ldr r1, =168000000
    str r1, [r0]
    nop
    ldr r1, =8000000
    str r1, [r0]
    nop
    ldr r1, =16000000
    str r1, [r0]
    wfi
    b .
.ltorg
