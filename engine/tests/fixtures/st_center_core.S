/* Center-aligned PWM, CMS direction IRQ selection and buffered CCR retiming.
 * SPDX-License-Identifier: GPL-3.0-or-later */
.syntax unified
.cpu cortex-m4
.thumb
.section .text
.word 0x2001f000
.word reset + 1
.org (16+28)*4
.word timer2 + 1
.org 0x100
.global reset
reset:
    ldr r4, =0x40023800
    ldr r5, =0x20000000
    ldr r6, =0x40000000
    ldr r7, =0x40000400
    ldr r0, =0x100001
    str r0, [r4, #0x30]
    movs r0, #3
    str r0, [r4, #0x40]
    ldr r2, =0x40020000
    ldr r0, =0x02000011
    str r0, [r2, #32]             /* PA0/PA1 AF1, PA6 AF2 */
    ldr r0, =0x200a
    str r0, [r2]
    ldr r0, =0xe000e100
    ldr r1, =0x10000000
    str r1, [r0]
    movs r0, #15
    str r0, [r6, #40]
    movs r0, #9
    str r0, [r6, #44]
    movs r0, #(CENTER_CMS << 5)
    str r0, [r6]
    ldr r0, =0x7868
    str r0, [r6, #24]             /* ch1 PWM1+PE, ch2 PWM2+PE */
    movs r0, #3
    str r0, [r6, #52]
    movs r0, #7
    str r0, [r6, #56]
    movs r0, #1
    str r0, [r6, #20]
    movs r0, #0
    str r0, [r6, #16]
#ifdef COMPARE_IRQ
    movs r0, #2
#else
    movs r0, #1
#endif
    str r0, [r6, #12]
    movs r0, #0x11
    str r0, [r6, #32]             /* PWM can already drive before CEN */
    movs r0, #((CENTER_CMS << 5) | 1)
    str r0, [r6]
    movs r0, #31
    str r0, [r7, #40]
    movs r0, #4
    str r0, [r7, #44]
    movs r0, #0x60
    str r0, [r7]
    movs r0, #0x68
    str r0, [r7, #24]
    movs r0, #2
    str r0, [r7, #52]
    movs r0, #1
    str r0, [r7, #20]
    movs r0, #0
    str r0, [r7, #16]
    movs r0, #1
    str r0, [r7, #32]
    movs r0, #0x61
    str r0, [r7]
    /* ODR must not replace the selected alternate-function producer. */
    movs r0, #0
    str r0, [r2, #20]
    ldr r0, =0x07405408
    str r0, [r4, #4]
    ldr r0, =0x9400
    str r0, [r4, #8]
    ldr r0, =0x01010083
    str r0, [r4]
    ldr r0, =0x9402
    str r0, [r4, #8]
wait:
    wfi
    ldr r0, [r5]
    cmp r0, #3
    blo wait
    movs r0, #0
    str r0, [r7]
    ldr r0, =0x40020000
    ldr r1, [r0, #16]
    str r1, [r5, #20]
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
    str r2, [r0, #4]
    ldr r2, =0x40000000
    ldr r3, [r2, #16]
    str r3, [r0, #8]
    ldr r3, [r2]
    str r3, [r0, #24]
    ldr r3, [r2, #36]
    str r3, [r0, #28]
    movs r3, #0
    str r3, [r2, #16]
    cmp r1, #1
    bne later
    movs r3, #7
    str r3, [r2, #52]             /* preload: reaches comparator at next UEV */
    ldr r2, =0x40023800
    ldr r3, =0x9802
    str r3, [r2, #8]              /* CPU stays 168; timer kernel 84 -> 42 */
later:
    cmp r1, #3
    bne return_irq
    ldr r2, =0x40000000
    movs r3, #0
    str r3, [r2]
return_irq:
    bx lr
.ltorg
