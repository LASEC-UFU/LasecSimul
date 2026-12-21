/* Two descriptor-backed timers, APB retiming while WFI, no native timer IP.
 * SPDX-License-Identifier: GPL-3.0-or-later */
.syntax unified
.cpu cortex-m4
.thumb
.section .text
.word 0x2001f000
.word reset + 1
.org (16+28)*4
.word timer2 + 1
.word timer3 + 1
.org 0x100
.global reset
reset:
    ldr r4, =0x40023800
    ldr r5, =0x20000000
    ldr r6, =0x40000000
    ldr r7, =0x40000400
    ldr r0, =0xe000e100
    ldr r1, =0x30000000
    str r1, [r0]
    movs r0, #3
    str r0, [r4, #0x40]
    movs r0, #15
    str r0, [r6, #40]
    movs r0, #9
    str r0, [r6, #44]
    movs r0, #1
    str r0, [r6, #20]
    movs r0, #0
    str r0, [r6, #16]
    movs r0, #1
    str r0, [r6, #12]
    str r0, [r6]                   /* cycle 20: TIM2 start */
    movs r0, #31
    str r0, [r7, #40]
    movs r0, #4
    str r0, [r7, #44]
    movs r0, #1
    str r0, [r7, #20]
    movs r0, #0
    str r0, [r7, #16]
    movs r0, #1
    str r0, [r7, #12]
    str r0, [r7]                   /* cycle 31: TIM3 start */
    ldr r0, =0x07405408
    str r0, [r4, #4]
    ldr r0, =0x9400
    str r0, [r4, #8]               /* APB1/4; timer kernel 8 MHz */
    ldr r0, =0x01010083
    str r0, [r4]
    ldr r0, =0x9402
    str r0, [r4, #8]               /* pending 168 MHz; kernel 84 MHz */
wait:
    wfi
    ldr r0, [r5]
    cmp r0, #3
    blo wait
    ldr r0, [r5, #4]
    cmp r0, #3
    blo wait
    movs r0, #0x5a
    str r0, [r5, #16]
idle:
    wfi
    b idle
timer2:
    ldr r0, =0x20000000
    ldr r1, [r0]
    adds r1, #1
    str r1, [r0]
    mrs r2, ipsr
    str r2, [r0, #8]
    ldr r2, =0x40000000
    movs r3, #0
    str r3, [r2, #16]
    cmp r1, #1
    bne skip_retime
    ldr r2, =0x40023800
    ldr r3, =0x9802
    str r3, [r2, #8]               /* HCLK stays 168; APB1/8 -> 42 MHz */
skip_retime:
    cmp r1, #3
    bne return2
    ldr r2, =0x40000000
    movs r3, #0
    str r3, [r2]
return2:
    bx lr
timer3:
    ldr r0, =0x20000000
    ldr r1, [r0, #4]
    adds r1, #1
    str r1, [r0, #4]
    mrs r2, ipsr
    str r2, [r0, #12]
    ldr r2, =0x40000400
    movs r3, #0
    str r3, [r2, #16]
    cmp r1, #3
    bne return3
    str r3, [r2]
return3:
    bx lr
.ltorg
