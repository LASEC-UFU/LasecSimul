/* GPIO interrupt through SYSCFG/EXTI/NVIC; externally supplied fixed clock.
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
.org (16+7)*4
.word handler + 1
.org 0x100
.global reset
reset:
    ldr r0, =0x40013800
    movs r1, #0x10
    str r1, [r0, #8]
    ldr r0, =0x40013c00
    movs r1, #2
    str r1, [r0, #8]
    str r1, [r0, #12]
    str r1, [r0, #0]
    ldr r0, =0xe000e100
    movs r1, #0x80
    str r1, [r0]
    ldr r0, =0x20000000
    movs r1, #0x5a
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
    ldr r2, =0x40013c00
    ldr r1, [r2, #20]
    str r1, [r0, #8]
    movs r1, #2
    str r1, [r2, #20]
    bx lr
.ltorg
