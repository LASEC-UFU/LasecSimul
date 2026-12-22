/* Full-duplex USART2/USART3 across physical GPIO wires; independent IRQs.
 * SPDX-License-Identifier: GPL-3.0-or-later */
.syntax unified
.cpu cortex-m4
.thumb
.section .text
.word 0x2001f000
.word reset + 1
.org (16+38)*4
.word irq2 + 1
.word irq3 + 1
.org 0x100
.global reset
reset:
    ldr r4, =0x40023800
    ldr r5, =0x20000000
    ldr r6, =0x40004400
    ldr r7, =0x40004800
#ifdef AMBIGUOUS
    ldr r0, =0x100007
#else
    ldr r0, =0x100003
#endif
    str r0, [r4, #0x30]
    ldr r0, =0x60003
    str r0, [r4, #0x40]
    ldr r2, =0x40020000
    ldr r0, =0x7700
    str r0, [r2, #32]
    movs r0, #0xa0
    str r0, [r2]
    ldr r2, =0x40020400
#ifdef WRONG_AF
    ldr r0, =0x2700
#else
    ldr r0, =0x7700
#endif
    str r0, [r2, #36]
    ldr r0, =0xa00000
    str r0, [r2]
#ifdef AMBIGUOUS
    ldr r2, =0x40020800
    ldr r0, =0x7000
    str r0, [r2, #36]
    ldr r0, =0x800000
    str r0, [r2]
#endif
    ldr r0, =USART_BRR
    str r0, [r6, #8]
    str r0, [r7, #8]
    ldr r0, =USART_STOP
    str r0, [r6, #16]
    str r0, [r7, #16]
    ldr r0, =0xe000e104
    movs r1, #192
    str r1, [r0]
    ldr r0, =(0x202c | USART_FORMAT)
    str r0, [r6, #12]
    str r0, [r7, #12]
    movs r0, #0x55
    str r0, [r5, #24]
    ldr r0, [r6]
    movs r0, #0x55
    str r0, [r6, #4]
next:
    ldr r0, [r6]
    tst r0, #128
    beq next
    movs r0, #0xa6
    str r0, [r6, #4]
last:
    ldr r0, [r6]
    tst r0, #128
    beq last
    ldr r0, =0x1ff
    str r0, [r6, #4]
finish:
    ldr r0, [r5]
    ldr r1, [r5, #4]
    cmp r0, #3
    blo finish
    cmp r1, #3
    blo finish
    ldr r0, [r6]
    ldr r1, [r7]
    ands r0, r1
    tst r0, #64
    beq finish
    movs r0, #0x5a
    str r0, [r5, #16]
idle:
    wfi
    b idle
irq2:
    ldr r0, =0x20000000
    ldr r1, [r0]
    add r2, r1, #1
    str r2, [r0]
    add r0, #32
    add r0, r0, r1, lsl #3
    ldr r2, =0x40004400
    ldr r3, [r2]
    str r3, [r0]
    ldr r3, [r2, #4]
    str r3, [r0, #4]
    bx lr
irq3:
    ldr r0, =0x20000000
    ldr r1, [r0, #4]
    add r2, r1, #1
    str r2, [r0, #4]
    add r0, #64
    add r0, r0, r1, lsl #3
    ldr r2, =0x40004800
    ldr r3, [r2]
    str r3, [r0]
    ldr r3, [r2, #4]
    str r3, [r0, #4]
    eor r3, r3, #0x5a
    str r3, [r2, #4]
    cmp r1, #0
    bne return_irq
    ldr r0, =0x40023800
    ldr r1, =0x1400
    str r1, [r0, #8]
return_irq:
    bx lr
.ltorg
