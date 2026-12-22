/* Core-side memory master changes data and already translated RAM code.
 * The GPIO command register belongs only to the private conformance harness.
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
    ldr r4, =0x20001001
    ldr r5, =0x20000000
    ldr r6, =0x40020000
    ldr r0, =0x40023830
    ldr r1, =0x100001
    str r1, [r0]
    movs r0, #1
    str r0, [r6]
    ldr r0, =0x47702001
    str r0, [r4, #-1]
    blx r4
    str r0, [r5]
    ldr r7, =0x21001001
    blx r7
    str r0, [r5, #4]
    movs r0, #1
    str r0, [r6, #24]
    blx r4
    str r0, [r5, #8]
    blx r7
    str r0, [r5, #12]
    ldr r0, =0x20002000
    ldr r1, =0x11223344
    str r1, [r0]
    movs r0, #2
    str r0, [r6, #24]
    ldr r0, =0x20002004
    ldr r0, [r0]
    str r0, [r5, #16]
    movs r0, #4
    str r0, [r6, #24]
    movs r0, #0x5a
    str r0, [r5, #20]
idle:
    wfi
    b idle
.ltorg
