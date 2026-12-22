/* TIM2 TRGO -> TIM3 ITR1, two AF outputs and nominal RCC retiming.
 * SPDX-License-Identifier: GPL-3.0-or-later */
.syntax unified
.cpu cortex-m4
.thumb
.section .text
.word 0x2001f000
.word reset + 1
.org 15*4
.word tick + 1
.org (16+29)*4
.word handler + 1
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
    ldr r0, =0x02000001
    str r0, [r2, #32]
    ldr r0, =0x2002
    str r0, [r2]
    movs r0, #(MASTER_MMS << 4)
    str r0, [r6, #4]
    movs r0, #7
    str r0, [r6, #40]
    movs r0, #5
    str r0, [r6, #44]
    ldr r0, =0x7060
    str r0, [r6, #24]
    str r0, [r6, #28]
    movs r0, #2
    str r0, [r6, #52]
    movs r0, #3
    str r0, [r6, #56]
    movs r0, #4
    str r0, [r6, #60]
    movs r0, #1
    str r0, [r6, #64]
#ifdef CENTER_MASTER
    movs r0, #0x60
    str r0, [r6]
#endif
    movs r0, #1
    str r0, [r6, #20]
    str r0, [r6, #32]
    movs r0, #0
    str r0, [r6, #16]
#if SLAVE_SMS == 7
    movs r0, #0
#else
    movs r0, #15
#endif
    str r0, [r7, #40]
    movs r0, #3
    str r0, [r7, #44]
    movs r0, #0x68
    str r0, [r7, #24]
    movs r0, #2
    str r0, [r7, #52]
    movs r0, #1
    str r0, [r7, #20]
    str r0, [r7, #32]
    movs r0, #0
    str r0, [r7, #16]
#if defined(BAD_ITR) || defined(BAD_TRC)
    movs r0, #SLAVE_SMS
#else
    movs r0, #(0x10 | SLAVE_SMS)
#endif
    str r0, [r7, #8]
#ifdef TRC_CHANNEL
    movs r0, #0
    str r0, [r7, #32]
    ldr r0, =0xffff
    str r0, [r7, #44]
#if TRC_CHANNEL == 0
    ldr r0, =(3 | (TRC_DIV << 2) | 0xf0)
    str r0, [r7, #24]
#elif TRC_CHANNEL == 1
    ldr r0, =(0x68 | ((3 | (TRC_DIV << 2) | 0xf0) << 8))
    str r0, [r7, #24]
#else
    ldr r0, =((3 | (TRC_DIV << 2) | 0xf0) << (8 * (TRC_CHANNEL % 2)))
    str r0, [r7, #28]
#endif
#if TRC_CHANNEL == 0
    ldr r0, =(1 | (TRC_POL << 1))
#else
    ldr r0, =(((1 | (TRC_POL << 1)) << (4 * TRC_CHANNEL)) | 1)
#endif
    str r0, [r7, #32]
#endif
    ldr r0, =0xe000e100
    ldr r1, =0x20000000
    str r1, [r0]
#ifdef TRC_CHANNEL
    movs r0, #(2 << TRC_CHANNEL)
#elif SLAVE_SMS == 7
    movs r0, #2
#else
    movs r0, #64
#endif
    str r0, [r7, #12]
    ldr r0, =0x1400
    str r0, [r4, #8]
    ldr r0, =0xe000e010
    ldr r1, =959
    str r1, [r0, #4]
    movs r1, #0
    str r1, [r0, #8]
    movs r1, #7
    str r1, [r0]
    movs r0, #0x55
    str r0, [r5, #24]
#if SLAVE_SMS == 6
    movs r0, #0
#else
    movs r0, #1
#endif
    str r0, [r7]
#ifdef CENTER_MASTER
    movs r0, #0x61
#else
    movs r0, #1
#endif
    str r0, [r6]
#if MASTER_MMS == 0
    movs r0, #1
    mov r8, r0
    str r0, [r6, #20]
#endif
wait:
    ldr r0, [r5, #12]
    cmp r0, #0
    bne done
#if MASTER_MMS == 0
    ldr r0, [r5]
    cmp r0, r8
    blo wait
    cmp r0, #3
    bhs sleep_wait
    add r8, r8, #1
    movs r0, #1
    str r0, [r6, #20]
    b wait
#endif
sleep_wait:
    wfi
    b wait
done:
    movs r0, #0
    str r0, [r7, #12]
    ldr r0, [r6]
    bic r0, r0, #1
    str r0, [r6]
    ldr r0, [r7]
    bic r0, r0, #1
    str r0, [r7]
    ldr r0, [r7, #36]
    str r0, [r5, #20]
    movs r0, #0x5a
    str r0, [r5, #16]
idle:
    wfi
    b idle
tick:
    ldr r0, =0x20000000
    movs r1, #1
    str r1, [r0, #12]
    ldr r0, =0xe000e010
    movs r1, #0
    str r1, [r0]
    bx lr
handler:
    ldr r0, =0x20000000
    ldr r1, [r0]
    adds r3, r1, #1
    str r3, [r0]
#ifdef TRC_CHANNEL
    add r1, r1, r1, lsl #2
    lsls r1, #2
#else
    lsls r1, #4
#endif
    adds r0, #32
    adds r0, r1
    ldr r2, =0x40000400
    ldr r3, [r2, #16]
    str r3, [r0]
    ldr r3, [r2, #36]
    str r3, [r0, #4]
    ldr r3, [r2]
    str r3, [r0, #8]
    mrs r3, ipsr
    str r3, [r0, #12]
#ifdef TRC_CHANNEL
    ldr r3, [r2, #(52 + TRC_CHANNEL * 4)]
    str r3, [r0, #16]
#endif
    movs r3, #0
    str r3, [r2, #16]
    ldr r0, =0x20000000
    ldr r1, [r0]
    cmp r1, #1
    bne return_irq
    ldr r0, =0x40023800
    ldr r1, =0x1000
    str r1, [r0, #8]
return_irq:
    bx lr
.ltorg
