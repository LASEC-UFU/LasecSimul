/* Deterministic clock changes, or readiness IRQ + SysTick/WFI variant.
 * SPDX-License-Identifier: GPL-3.0-or-later */
.syntax unified
.cpu cortex-m4
.thumb
#ifndef STACK_TOP
#define STACK_TOP 0x2001f000
#endif
#ifndef RCC_PLL_WORD
#define RCC_PLL_WORD 0x07405408
#endif
#ifndef RCC_AHB_FIXED
#define RCC_AHB_FIXED 0x100000
#endif
.section .text
.word STACK_TOP
.word reset + 1
.org 15*4
.word systick + 1
.org (16+5)*4
.word ready_irq + 1
.org 0x100
.global reset
reset:
    ldr r4, =0x40023800
    ldr r5, =0x20000000
#ifdef RCC_IRQ
    ldr r0, =0xe000e010
    movs r1, #159
    str r1, [r0, #4]
    movs r1, #0
    str r1, [r0, #8]
    movs r1, #7
    str r1, [r0]
    ldr r0, =0xe000e100
    movs r1, #32
    str r1, [r0]
    ldr r0, =0x1800
    str r0, [r4, #12]
    ldr r0, =RCC_PLL_WORD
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
    cmp r0, #2
    bne wait
    ldr r0, [r5, #24]
    cmp r0, #1
    bne wait
    movs r0, #0x5a
    str r0, [r5, #16]
#else
    ldr r6, =0x40020000              /* 3 */
    ldr r0, =(RCC_AHB_FIXED|1)
    str r0, [r4, #0x30]             /* 5: GPIOA gate */
    movs r0, #1
    str r0, [r6]                    /* 7: PA0 output */
#ifdef BAD_PLL
    ldr r0, =0x07405401             /* M1: rejected when enabling PLL */
#else
    ldr r0, =RCC_PLL_WORD
#endif
    str r0, [r4, #4]                /* 9: M8 N336 P2 Q7 HSE */
    ldr r0, =0x9400
    str r0, [r4, #8]                /* 11: APB1/4 APB2/2 */
    ldr r0, =0x01010083
    str r0, [r4]                    /* 13: HSE/PLL ON */
    ldr r0, =0x9402
    str r0, [r4, #8]                /* 15: pending PLL switch */
    .rept 64
    nop                            /* 16..79; RDY switches at boundary 61 */
    .endr
    ldr r0, [r4, #8]                /* 80 */
    str r0, [r5]
    movs r0, #1
    str r0, [r6, #24]               /* 83: PA0 high */
    ldr r0, =0x9482
    str r0, [r4, #8]                /* 85: HCLK/2 = 84 MHz */
    ldr r0, [r4, #8]
    str r0, [r5, #4]
    ldr r0, =0x10000
    str r0, [r6, #24]               /* 89: PA0 low */
    ldr r0, =0x9401
    str r0, [r4, #8]                /* 91: HSE 8 MHz */
    ldr r0, [r4, #8]
    str r0, [r5, #8]
    movs r0, #1
    str r0, [r6, #24]               /* 95: PA0 high */
    ldr r0, =0x9400
    str r0, [r4, #8]                /* 97: HSI 16 MHz */
    ldr r0, [r4, #8]
    str r0, [r5, #12]
    ldr r0, =0x10000
    str r0, [r6, #24]               /* 101: PA0 low */
    movs r0, #0x5a
    str r0, [r5, #16]               /* 103: complete */
#endif
idle:
    wfi
    b idle
ready_irq:
    ldr r0, =0x20000000
    ldr r1, [r0]
    adds r1, #1
    str r1, [r0]
    mrs r1, ipsr
    str r1, [r0, #4]
    ldr r2, =0x40023800
    ldr r1, [r2, #12]
    str r1, [r0, #8]
    ldr r1, =0x181800
    str r1, [r2, #12]
    bx lr
systick:
    ldr r0, =0xe000e010
    movs r1, #0
    str r1, [r0]
    ldr r0, =0x20000000
    movs r1, #1
    str r1, [r0, #24]
    mrs r1, ipsr
    str r1, [r0, #28]
    bx lr
.ltorg
