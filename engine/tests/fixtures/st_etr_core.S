/* ETR AF alias, external clock/filter/clear, TI2 controls and SysTick finish.
 * SPDX-License-Identifier: GPL-3.0-or-later */
.syntax unified
.cpu cortex-m4
.thumb
.section .text
.word 0x2001f000
.word reset + 1
.org 15*4
.word tick + 1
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
    ldr r0, =0x00100111
#else
    ldr r0, =0x111
#endif
    str r0, [r7, #32]
#ifdef AMBIGUOUS
    ldr r0, =0x82a
#else
    movs r0, #0x2a
#endif
    str r0, [r7]
#ifdef BINDING
    /* Stopped PWM starts high. Enabling clear must sample the already-high
     * ETR and publish low at this same virtual instant, without a CPU tick. */
    movs r0, #5
    str r0, [r6, #44]
    movs r0, #2
    str r0, [r6, #60]
    movs r0, #0x60
    str r0, [r6, #28]
    movs r0, #1
    str r0, [r6, #20]
    ldr r0, =0x100
    str r0, [r6, #32]
    movs r0, #0xe0
    str r0, [r6, #28]
    movs r0, #0x55
    str r0, [r5, #24]
binding_idle:
    wfi
    b binding_idle
#endif
    ldr r0, =0x0100
    str r0, [r6, #24]            /* TI2 control, ETR is independent */
#ifdef CLEAR_OUTPUT
    movs r0, #0xe8
#else
    movs r0, #0x68
#endif
    str r0, [r6, #28]
#ifdef EXTERNAL_COUNT
    movs r0, #0
#else
    movs r0, #7
#endif
    str r0, [r6, #40]
    movs r0, #5
    str r0, [r6, #44]
    movs r0, #2
    str r0, [r6, #60]
#ifdef CENTER_OUTPUT
    movs r0, #0x60
    str r0, [r6]
#endif
    movs r0, #1
    str r0, [r6, #20]
    movs r0, #0
    str r0, [r6, #16]
    ldr r0, =0x100
    str r0, [r6, #32]
    ldr r0, =ETR_SMCR
    str r0, [r6, #8]
    ldr r0, =0xe000e100
    ldr r1, =0x10000000
    str r1, [r0]
    movs r0, #IRQ_MASK
    str r0, [r6, #12]
#ifdef CENTER_OUTPUT
    movs r0, #0x61
#elif defined(TRIGGER_START)
    movs r0, #0
#else
    movs r0, #1
#endif
    str r0, [r6]
    ldr r0, =0x1400
    str r0, [r4, #8]             /* kernel 16 -> 8, CPU unchanged */
    ldr r0, =0xe000e010
    ldr r1, =959
    str r1, [r0, #4]
    movs r1, #0
    str r1, [r0, #8]
    movs r1, #7
    str r1, [r0]
    movs r0, #0x55
    str r0, [r5, #24]
wait:
    wfi
    ldr r0, [r5, #12]
    cmp r0, #0
    beq wait
    movs r0, #0
    str r0, [r6, #12]
    ldr r0, [r6]
    bic r0, r0, #1
    str r0, [r6]
    ldr r0, [r6, #36]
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
    lsls r1, #4
    adds r0, #32
    adds r0, r1
    ldr r2, =0x40000000
    ldr r3, [r2, #16]
    str r3, [r0]
    ldr r3, [r2, #36]
    str r3, [r0, #4]
    ldr r3, [r2]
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
    str r1, [r0, #8]             /* restore kernel 16 MHz */
return_irq:
    bx lr
.ltorg
