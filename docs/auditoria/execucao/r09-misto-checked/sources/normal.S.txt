/* F411CE reset-HSI slice: RCC gates, PA0 EXTI0, PC13 output, SRAM top.
 * SPDX-License-Identifier: GPL-3.0-or-later */
.syntax unified
.cpu cortex-m4
.thumb
.section .text
.word 0x20020000
.word reset + 1
.org (16+6)*4
.word handler + 1
.org 0x100
.global reset
reset:
    ldr r0, =0x40023800
    movs r1, #5
    str r1, [r0, #0x30]
    movw r1, #0x4000
    str r1, [r0, #0x44]
    ldr r0, =0x40020800
    ldr r1, =0x04000000
    str r1, [r0]
    ldr r0, =0x40013800
    movs r1, #0
    str r1, [r0, #8]
    ldr r0, =0x40013c00
    movs r1, #1
    str r1, [r0]
    str r1, [r0, #8]
    str r1, [r0, #12]
    ldr r0, =0xe000e100
    movs r1, #64
    str r1, [r0]
    ldr r0, =0x20000000
    ldr r1, =0x411ce
    str r1, [r0, #12]
wait:
    wfi
    b wait
handler:
    ldr r0, =0x20000000
    ldr r1, [r0]
    adds r1, #1
    str r1, [r0]
    mrs r1, ipsr
    str r1, [r0, #4]
    ldr r2, =0x40020000
    ldr r1, [r2, #16]
    ands r1, #1
    str r1, [r0, #8]
    ldr r2, =0x40020800
    cmp r1, #0
    ite ne
    movne r1, #0x2000
    moveq r1, #0x20000000
    str r1, [r2, #24]
    ldr r2, =0x40013c00
    movs r1, #1
    str r1, [r2, #20]
    bx lr
.ltorg
