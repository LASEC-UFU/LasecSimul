/* USART2 physical TX/RX loopback, IRQ38 and APB retiming during traffic.
 * SPDX-License-Identifier: GPL-3.0-or-later */
.syntax unified
.cpu cortex-m4
.thumb
.section .text
.word 0x2001f000
.word reset + 1
.org (16+38)*4
.word handler + 1
.org 0x100
.global reset
reset:
    ldr r4, =0x40023800
    ldr r5, =0x20000000
    ldr r6, =0x40004400
    ldr r7, =0x40020000
    ldr r0, =0x100001
    str r0, [r4, #0x30]
    ldr r0, =0x20003
    str r0, [r4, #0x40]
#ifdef WRONG_AF
    ldr r0, =0x2700
#else
    ldr r0, =0x7700
#endif
    str r0, [r7, #32]
    movs r0, #0xa0
    str r0, [r7]
    ldr r0, =USART_BRR
    str r0, [r6, #8]
    ldr r0, =USART_STOP
    str r0, [r6, #16]
#ifdef BAD_DMA
    movs r0, #64
    str r0, [r6, #20]
#endif
    ldr r0, =0xe000e104
    movs r1, #64
    str r1, [r0]
    ldr r0, =(0x202c | USART_FORMAT)
    str r0, [r6, #12]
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
    cmp r0, #3
    blo finish
    ldr r0, [r6]
    tst r0, #64
    beq finish
    movs r0, #0x5a
    str r0, [r5, #16]
idle:
    wfi
    b idle
handler:
    ldr r0, =0x20000000
    ldr r1, [r0]
    add r2, r1, #1
    str r2, [r0]
    add r0, r0, #32
    add r0, r0, r1, lsl #3
    ldr r2, =0x40004400
    ldr r3, [r2]
    str r3, [r0]
    ldr r3, [r2, #4]
    str r3, [r0, #4]
    cmp r1, #0
    bne return_irq
    ldr r0, =0x40023800
    ldr r1, =0x1400
    str r1, [r0, #8]
return_irq:
    bx lr
.ltorg
