/* Direct rising + indirect falling input capture, filters/PSC/overcapture.
 * SPDX-License-Identifier: GPL-3.0-or-later */
.syntax unified
.cpu cortex-m4
.thumb
.section .text
.word 0x2001f000
.word reset + 1
.org (16+28)*4
.word handler + 1
.org 0x100
.global reset
reset:
    ldr r4, =0x40023800
    ldr r5, =0x20000000
    ldr r6, =0x40000000
    ldr r7, =0x40020000
    ldr r0, =0x100001
    str r0, [r4, #0x30]
    movs r0, #3
    str r0, [r4, #0x40]
#ifdef AMBIGUOUS
    ldr r0, =0x00100001
    str r0, [r7, #32]
    ldr r0, =0x802
#else
    movs r0, #1
    str r0, [r7, #32]
    movs r0, #2
#endif
    str r0, [r7]
#ifdef OVERCAPTURE
    movs r0, #1
#elif defined(IC_FILTER)
    ldr r0, =0x3231
#elif defined(IC_PRESCALE)
    ldr r0, =0x0605
#else
    ldr r0, =0x0201
#endif
    str r0, [r6, #24]
    movs r0, #0
    str r0, [r6, #40]
    ldr r0, =0xffff
    str r0, [r6, #44]
    movs r0, #1
    str r0, [r6, #20]
    movs r0, #0
    str r0, [r6, #16]
#ifdef OVERCAPTURE
    movs r0, #11
#else
    movs r0, #0x31
#endif
    str r0, [r6, #32]
#ifdef OVERCAPTURE
    movs r0, #2
#else
    movs r0, #6
#endif
    str r0, [r6, #12]
    ldr r0, =0xe000e100
    ldr r1, =0x10000000
    str r1, [r0]
    movs r0, #1
    str r0, [r6]
    ldr r0, =0x1400
    str r0, [r4, #8]             /* kernel 16 -> 8, CPU stays 16 MHz */
    movs r0, #0x55
    str r0, [r5, #24]
wait:
    wfi
    ldr r0, [r5]
#ifdef OVERCAPTURE
    cmp r0, #1
#elif defined(IC_PRESCALE)
    cmp r0, #2
#else
    cmp r0, #6
#endif
    blo wait
    movs r0, #0
    str r0, [r6, #32]            /* stop capture before stopping counter */
    str r0, [r6]
    movs r0, #0x5a
    str r0, [r5, #16]
idle:
    wfi
    b idle
handler:
    ldr r0, =0x20000000
    ldr r1, [r0]
    adds r2, r1, #1
    str r2, [r0]
    lsls r1, #4
    adds r0, #32
    adds r0, r1
    ldr r2, =0x40000000
    ldr r3, [r2, #16]
    str r3, [r0]
    ldr r3, [r2, #52]
    str r3, [r0, #4]
    ldr r3, [r2, #56]
    str r3, [r0, #8]
    mrs r3, ipsr
    str r3, [r0, #12]
    movs r3, #0
    str r3, [r2, #16]
    ldr r0, =0x20000000
    ldr r1, [r0]
    cmp r1, #1
    bne return_irq
    ldr r0, =0x40023800
    ldr r1, =0x1000
    str r1, [r0, #8]             /* kernel 8 -> 16, including pending filter */
return_irq:
    bx lr
.ltorg
