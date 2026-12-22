/* Own nominal-HSI firmware for checked/Core IRQ throughput, not silicon cycles.
 * SPDX-License-Identifier: GPL-3.0-or-later */
.syntax unified
.cpu cortex-m4
.thumb
#ifndef IRQ_HZ
#define IRQ_HZ 100000
#endif
.section .text
.word 0x20020000
.word reset + 1
.org (16+28)*4
.word timer2 + 1
.org 0x100
.global reset
reset:
    ldr r4, =0x40023800
    ldr r5, =0x40000000
    movs r0, #1
    str r0, [r4, #0x40]
    movs r0, #0
    str r0, [r5, #40]
    ldr r0, =(16000000 / IRQ_HZ - 1)
    str r0, [r5, #44]
    movs r0, #1
    str r0, [r5, #20]
    movs r0, #0
    str r0, [r5, #16]
    movs r0, #1
    str r0, [r5, #12]
    ldr r1, =0xe000e100
    ldr r2, =0x10000000
    str r2, [r1]
    str r0, [r5]
wait:
    wfi
    b wait
timer2:
    ldr r0, =0x40000000
    movs r1, #0
    str r1, [r0, #16]
    ldr r0, =0x20000000
    ldr r1, [r0]
#ifdef BROKEN_COUNTER
    adds r1, #2
#else
    adds r1, #1
#endif
    str r1, [r0]
    mrs r2, ipsr
    str r2, [r0, #4]
    bx lr
.ltorg
