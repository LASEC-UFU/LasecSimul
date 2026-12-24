/* Own Cortex-M3/SAM3X storage fixture, not Arduino/ROM firmware.
 * SPDX-License-Identifier: GPL-3.0-or-later */
.syntax unified
.cpu cortex-m3
.thumb
.section .text,"ax",%progbits
.global reset, halt
.word 0x20088000
.word reset
.rept 13
.word unexpected
.endr
.word systick
.rept 44
.word unexpected
.endr
.word irq44
.org 0x100
.thumb_func
reset:
    ldr r7, =0x20070000
    ldr r1, =0xe000ed00
    ldr r0, [r1]
    str r0, [r7, #0]
    ldr r1, =0xe000ed88
    ldr r0, =0x00f00000
    str r0, [r1]
    ldr r0, [r1]
    str r0, [r7, #4]
    ldr r1, =0xe000e42c
    movs r0, #0xab
    strb r0, [r1]
    ldrb r0, [r1]
    str r0, [r7, #8]
    ldr r1, =0xe000ed08
    ldr r0, =0x00080000
    str r0, [r1]
    ldr r1, =0xe000e104
    movw r0, #0x1000
    str r0, [r1]
    dsb
    isb
    wfi
    ldr r1, =0xe000e014
    movs r0, #99
    str r0, [r1]
    movs r0, #0
    str r0, [r1, #4]
    movs r0, #7
    str r0, [r1, #-4]
    dsb
    isb
    wfi
    b halt
.ltorg
.org 0x200
.thumb_func
irq44:
    mrs r0, ipsr
    str r0, [r7, #12]
    movs r0, #1
    str r0, [r7, #16]
    ldr r1, =0x50000000
    movs r0, #60
    str r0, [r1]
    bx lr
.ltorg
.org 0x240
.thumb_func
systick:
    mrs r0, ipsr
    str r0, [r7, #20]
    ldr r1, =0xe000e010
    movs r0, #0
    str r0, [r1]
    ldr r1, =0x50000000
    movs r0, #15
    str r0, [r1]
    bx lr
.ltorg
.org 0x280
.thumb_func
unexpected:
    ldr r1, =0x50000000
    movs r0, #255
    str r0, [r1]
    b unexpected
.ltorg
.org 0x300
.thumb_func
halt:
    b halt
